// VTMBRemastered_Viewer: renders game assets with the OpenBL renderer.
//
//   VTMBRemastered_Viewer --map sm_pier_1     fly through a map
//   VTMBRemastered_Viewer                     textured test cube

#include "camera.hpp"
#include "render_thread.hpp"

#include <random>

#include "openbl/formats/bsp.hpp"
#include "openbl/formats/visibility.hpp"
#include "openbl/formats/image_write.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/tth.hpp"
#include "openbl/formats/vtf.hpp"
#include "openbl/formats/zip.hpp"
#include "openbl/platform/window.hpp"
#include "openbl/render/glass_debris_renderer.hpp"
#include "openbl/render/asset_source.hpp"
#include "openbl/render/character_renderer.hpp"
#include "openbl/render/god_light.hpp"
#include "openbl/render/map_materials.hpp"
#include "openbl/render/material_system.hpp"
#include "openbl/render/particle_renderer.hpp"
#include "openbl/render/rain_renderer.hpp"
#include "openbl/render/texture_upload.hpp"
#include "openbl/render/prop_renderer.hpp"
#include "openbl/render/sky_renderer.hpp"
#include "openbl/render/detail_prop_renderer.hpp"
#include "openbl/render/rope_renderer.hpp"
#include "openbl/render/ambient_occlusion.hpp"
#include "openbl/render/lamp_shadows.hpp"
#include "openbl/render/light_shafts.hpp"
#include "openbl/render/wet_reflections.hpp"
#include "openbl/render/wind.hpp"
#include "openbl/render/bloom.hpp"
#include "openbl/render/screen_feedback.hpp"
#include "openbl/render/sprite_renderer.hpp"
#include "openbl/render/world_renderer.hpp"
#include "openbl/audio/mixer.hpp"
#include "openbl/formats/mp3.hpp"
#include "openbl/formats/vcd.hpp"
#include "openbl/game/console.hpp"
#include "openbl/game/god_light.hpp"
#include "openbl/game/shaft_lights.hpp"
#include "openbl/game/rain_cover.hpp"
#include "openbl/game/conversation_body.hpp"
#include "openbl/game/eye_gaze.hpp"
#include "openbl/game/face.hpp"
#include "openbl/formats/expressions.hpp"
#include "openbl/formats/lip.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/game/camera.hpp"
#include "openbl/game/melee.hpp"
#include "openbl/game/npc_actions.hpp"
#include "openbl/game/npc_bodies.hpp"
#include "openbl/game/weapon_stances.hpp"
#include "openbl/game/npc_owner.hpp"
#include "openbl/game/npc_places.hpp"
#include "openbl/game/followers.hpp"
#include "openbl/game/ghoul_crouchers.hpp"
#include "openbl/game/ming_xiao.hpp"
#include "openbl/game/ming_xiao_tentacle.hpp"
#include "openbl/game/npc_comfort.hpp"
#include "openbl/game/npc_fires.hpp"
#include "openbl/game/npc_voices.hpp"
#include "openbl/game/andrei.hpp"
#include "openbl/game/andrei_blood.hpp"
#include "openbl/game/bach.hpp"
#include "openbl/game/chang_brothers.hpp"
#include "openbl/render/beam_renderer.hpp"
#include "openbl/render/footstep_renderer.hpp"
#include "openbl/render/shard_renderer.hpp"
#include "openbl/game/break_shards.hpp"
#include "openbl/game/broken_glass.hpp"
#include "openbl/game/glass_fracture.hpp"
#include "openbl/game/glass_sounds.hpp"
#include "openbl/game/lasting_blood.hpp"
#include "openbl/game/dust_motes.hpp"
#include "openbl/sim/breakable_surf.hpp"
#include "openbl/sim/beam.hpp"
#include "openbl/sim/env_particle.hpp"
#include "openbl/sim/light_dynamic.hpp"
#include "openbl/game/choreo_scenes.hpp"
#include "openbl/game/npc_patrols.hpp"
#include "openbl/game/scripted_sequences.hpp"
#include "openbl/sim/npc.hpp"
#include "openbl/game/anim_events.hpp"
#include "openbl/game/feed_animation.hpp"
#include "openbl/game/payphone_call.hpp"
#include "openbl/game/rats.hpp"
#include "openbl/game/tzimisce.hpp"
#include "openbl/game/tzimisce_headclaw.hpp"
#include "openbl/game/werewolf.hpp"
#include "openbl/game/zombies.hpp"
#include "openbl/sim/zombie.hpp"
#include "openbl/game/stealth_kill.hpp"
#include "openbl/sim/stealth_kill.hpp"
#include "openbl/game/npc_combat.hpp"
#include "openbl/game/discipline_victims.hpp"
#include "openbl/game/npc_reactions.hpp"
#include "openbl/game/hitboxes.hpp"
#include "openbl/game/ragdoll.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/boss_bars.hpp"
#include "openbl/game/damage_floaters.hpp"
#include "openbl/game/player_view.hpp"
#include "openbl/game/session.hpp"
#include "openbl/game/screen_shake.hpp"
#include "openbl/game/sound_player.hpp"
#include "openbl/game/terminal.hpp"
#include "openbl/game/travel.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/render/ui_renderer.hpp"
#include "openbl/rhi/vulkan.hpp"
#include "openbl/ui/character_sheet.hpp"
#include "openbl/ui/confirm_dialog.hpp"
#include "openbl/ui/console_dialog.hpp"
#include "openbl/ui/hotkeys_window.hpp"
#include "openbl/ui/inventory.hpp"
#include "openbl/ui/dialogue_box.hpp"
#include "openbl/ui/hud.hpp"
#include "openbl/ui/loading_screen.hpp"
#include "openbl/ui/sign.hpp"
#include "openbl/ui/terminal_screen.hpp"
#include "openbl/ui/info_window.hpp"
#include "openbl/ui/travel_map.hpp"
#include "openbl/ui/main_menu.hpp"
#include "openbl/ui/load_dialog.hpp"
#include "openbl/ui/wizard_screen.hpp"
#include "openbl/game/wizard.hpp"
#include "openbl/sim/advancement.hpp"
#include "openbl/sim/creation.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/ui/options_dialog.hpp"
#include "openbl/game/options.hpp"
#include "openbl/game/saves.hpp"
#include "openbl/game/wet_footsteps.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/localization.hpp"
#include "openbl/formats/wav.hpp"
#include "openbl/script/python_host.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/ranged.hpp"
#include "openbl/sim/reactions.hpp"
#include "openbl/sim/world.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include "openbl_textured_ps.h"
#include "openbl_textured_vs.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <deque>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <initializer_list>
#include <span>
#include <iostream>
#include <limits>
#include <memory>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

using namespace openbl;

namespace {

constexpr const char* kUsage =
    "usage: VTMBRemastered_Viewer [--game DIR] [--mod NAME]... [--mod-set NAME] [--map NAME] [--show TARGETNAME]... [--input TARGET,INPUT[,PARAM[,DELAY]]]... [--walk] [--third-person] [--clan NAME] [--female] [--npc-sequence NAME] [--pose NAME=VALUE]... [--flex CONTROLLER=VALUE]... [--pos X Y Z] [--angles PITCH YAW] [--fov DEG] [--size WxH] [--msaa N] [--cubemaps N] [--bloom on|off] [--ao on|off] [--shafts on|off] [--enhanced-water on|off] [--enhanced-rain on|off] [--tone-mapping on|off] [--wet-reflections on|off] [--puddles on|off] [--lamp-shadows on|off] [--skin on|off] [--wet-characters on|off] [--floor-reflections on|off] [--lasting-blood on|off] [--dust on|off] [--smooth-lighting on|off] [--soft-particles on|off] [--wind on|off] [--wet-footsteps on|off] [--realistic-glass on|off]\n"
    "                     [--light-scale F] [--fullbright] [--no-fog] [--no-water] [--no-envmap] [--no-bump] [--no-sprites] [--no-ropes] [--no-detail-props] [--no-cull] [--no-area-portals] [--no-prop-fade] [--no-cloth] [--no-shadows] [--no-light-styles] [--no-props] [--no-characters] [--screenshot out.png [--frames N | --capture-at SECONDS] [--hold KEY[@SECONDS[-UNTIL]],...] [--click SECONDS,...] [--wheel SECONDS,...] [--turn DEG/S]] [--time T] [--record-audio out.f32] [--sequence N [--fps F]] [--shots FILE --out DIR]\n"
    "                     [--validation] [--no-vsync] [--no-hud] [--dialogue-npc-lines] [--talk NAME [--pick N,...]] [--load SAVE] [--give ITEM]... [--hurt AMOUNT[,BITS[,SECONDS]]]... [--hurt-npc NAME,AMOUNT[,SECONDS[,GROUP]]]... [--zombie-grab SECONDS]\n"
    "                     [-console | -toconsole | -dev] [--console-line LINE]... [--console-entry TEXT]";

// A rough profile of the frame: the time each named part of it took,
// summed over the run and printed with a capture ("frames: ..."), for
// finding what a slow map spends its time on. The render thread's parts
// add theirs as well (read `totals` through snapshot()).
struct Profile {
    static inline std::map<std::string, double> totals;
    static inline std::mutex mutex;
    static void add(const char* name, double seconds) {
        const std::lock_guard lock(mutex);
        totals[name] += seconds;
    }
    static std::map<std::string, double> snapshot() {
        const std::lock_guard lock(mutex);
        return totals;
    }
    struct Scope {
        const char* name;
        std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
        explicit Scope(const char* n) : name(n) {}
        ~Scope() { add(name, std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count()); }
    };
    // The time since the last lap (or its making) goes to `name`.
    struct Lap {
        std::chrono::steady_clock::time_point last = std::chrono::steady_clock::now();
        void operator()(const char* name) {
            const auto now = std::chrono::steady_clock::now();
            add(name, std::chrono::duration<double>(now - last).count());
            last = now;
        }
    };
};

struct Options {
    std::optional<std::filesystem::path> game_dir;
    std::vector<std::string> mods; // Mods over the game, by id, folder name or path (docs/MODS.md).
    // --mod-set NAME: play this set of mods; with --mod, make it (or make it
    // anew) of those.
    std::optional<std::string> mod_set;
    std::vector<std::string> shown; // Targetnames of StartHidden brush entities to draw anyway.
    std::vector<std::string> inputs; // "target,Input,param,delay" sent to the map's entities at the start.
    std::vector<std::string> gives;  // Items put in the player's inventory at the start.
    std::vector<std::string> disciplines; // --discipline NAME[,LEVEL]: activated on the player at the start (the rating raised to LEVEL if below).
    // --hurt AMOUNT[,BITS[,SECONDS]]: plain damage to the player (Source's
    // hurtme) at the start, or at that scene time (screenshot runs).
    std::vector<std::string> hurts;
    // --hurt-npc NAME,AMOUNT[,SECONDS[,GROUP]]: plain damage to the NPCs of that name (else class) at that scene time
    // (screenshot runs); with GROUP, as a blow traced onto that hit group (Ming Xiao's tentacles).
    std::vector<std::string> npc_hurts;
    // --zombie-grab SECONDS: at that scene time the nearest zombie out of the
    // ground is put before the player and grabs them (screenshot runs).
    float zombie_grab = -1.0f;
    std::vector<std::string> python; // --python STATEMENT: run in __main__ at the start, as the console's "python".
    // The developer console (docs/UI.md#console), as the original's: -console
    // (and -toconsole) open it at the start, -dev only lets toggleconsole
    // open it (and sets developer 1); without any, it does not open.
    int console = 0; // 0: none; 1: -dev; 2: -console, -toconsole.
    bool developer = false;
    // --console-line LINE: submitted to it at the start, as if typed;
    // --console-entry TEXT: left typed in its entry (screenshot runs).
    std::vector<std::string> console_lines;
    std::optional<std::string> console_entry;
    bool walk = false; // Start walking at the player start instead of flying.
    bool third_person = false; // --third-person: start in the third-person view.
    // --hold W,Shift,Space@1.5,...: keys held down all along, or from a time on (screenshot runs).
    // Keys held from a time (pressed then) until another (none: the end).
    struct Held {
        platform::Key key;
        float from = 0, until = 1e30f;
        std::string name; // Set: a key by the original's name instead ("h", "LEFTARROW").
    };
    std::vector<Held> held;
    std::vector<float> clicks; // --click 1.0,1.3,...: the left mouse button pressed at these times (screenshot runs).
    std::vector<float> uses;   // --use 1.0,...: the right mouse button (a discipline's use) pressed at these times.
    std::vector<float> wheel;  // --wheel 1.0,...: the mouse wheel turned down a notch at these times.
    float turn = 0; // --turn DEG/S: the view turns at this rate while walking (screenshot runs).
    std::string clan = "Brujah"; // The player's clan (template Player_<clan>).
    bool female = false;
    render::CharacterOptions characters_options; // --npc-sequence, --pose.
    std::optional<std::string> map;
    std::optional<std::filesystem::path> load; // --load SAVE: an original save's map, player and globals.
    // --save-dir DIR: where the load menu looks (else OPENBL_SAVE_DIR, else
    // <game>/<last --mod, or Vampire>/save).
    std::optional<std::filesystem::path> save_dir;
    // --user-dir DIR: where OpenBL's own saves go (else the system's
    // per-user data folder): F9 writes save/quick.oblsave there, F12 loads it.
    std::optional<std::filesystem::path> user_dir;
    // --save PATH: write an OpenBL save of the game once a screenshot run ends.
    std::optional<std::filesystem::path> save_to;
    bool load_menu = false; // --load-menu: open the load menu.
    bool save_menu = false; // --save-menu: open the save menu over the game.
    std::optional<std::string> confirm; // --confirm TOKEN: ask a question over the menu (screenshots).
    // --menu-clicks X,Y;X,Y: clicks on the menus at 1280x720 points, one a
    // frame (as the menu block sees the mouse), and --menu-text TEXT typed first.
    std::vector<glm::vec2> menu_clicks;
    std::string menu_text;
    bool create = false;    // --create: start with character creation (New Game).
    std::vector<int> wizard_picks; // --wizard-picks N[,N...]: then answer its pop-ups so (1-based).
    std::optional<std::string> accept; // --accept NAME: then name the character and accept it.
    std::optional<std::string> options_menu; // --options [keyboard|mouse|audio|video|visual|gameplay]: open the options.
    std::optional<glm::vec3> position;
    std::optional<glm::vec2> angles; // pitch, yaw
    float light_scale = 1.0f;
    float fov = 75.0f;
    std::uint32_t width = 1600;
    std::uint32_t height = 900;
    bool fov_given = false, size_given = false; // --fov, --size: over the options' for this run.
    bool fullbright = false;
    bool props = true;
    bool light_styles = true;
    bool fog = true; // --no-fog: ignore the map's distance fog.
    bool water = true; // --no-water: no reflection and refraction passes (water shows its fog colour).
    bool envmaps = true; // --no-envmap: no environment-map reflections.
    bool bumpmaps = true; // --no-bump: normal maps ignored (world: flat lightmap; models: vertex lighting).
    bool sprites = true; // --no-sprites: no env_sprite glows and cones.
    bool ropes = true;   // --no-ropes: no keyframe_rope / move_rope cables.
    bool detail_props = true; // --no-detail-props: no grass and debris from the detail-prop lump.
    bool cull = true;    // --no-cull: draw the whole map in every view.
    bool area_portals = true; // --no-area-portals: every area portal open (closed doors do not hide areas).
    bool prop_fade = true; // --no-prop-fade: static props never fade with distance.
    bool characters = true;
    std::optional<std::filesystem::path> screenshot;
    std::optional<std::filesystem::path> record_audio; // The mix, as raw 32-bit floats, 44.1 kHz stereo.
    std::optional<std::filesystem::path> shots;     // Shot list: "name x y z pitch yaw" per line.
    std::filesystem::path shots_dir = ".";
    int frames = 0; // With --screenshot: frames to render before capturing.
    std::optional<float> capture_at; // --capture-at SECONDS: capture at this run time instead.
    std::optional<float> time; // Fixed scene clock in seconds (animated materials, light styles).
    // With --screenshot: capture this many consecutive frames, `sequence_fps`
    // apart in scene time starting at --time (or 0), as out_000.png, out_001.png, ...
    int sequence = 0;
    float sequence_fps = 30.0f;
    bool validation = false;
    bool vsync = true;
    std::optional<std::uint32_t> msaa; // --msaa N: anti-aliasing samples over the options' for this run.
    // --cubemaps N: the maps' cubemaps drawn from the map at N texels a side
    // (0: as stored) over the options' for this run.
    std::optional<std::uint32_t> cubemaps;
    std::optional<bool> bloom; // --bloom on|off: over the options' for this run.
    std::optional<bool> occlusion; // --ao on|off: ambient occlusion, over the options' for this run.
    std::optional<bool> shafts;    // --shafts on|off: light shafts, over the options' for this run.
    std::optional<bool> enhanced_water; // --enhanced-water on|off: enhanced water, likewise.
    std::optional<bool> enhanced_rain;  // --enhanced-rain on|off: enhanced rain, likewise.
    std::optional<bool> tone_mapping;   // --tone-mapping on|off: tone mapping, likewise.
    std::optional<bool> wet_reflections; // --wet-reflections on|off: wet reflections, likewise.
    std::optional<bool> puddles;         // --puddles on|off: puddles, likewise.
    std::optional<bool> lamp_shadows;    // --lamp-shadows on|off: lamp shadows, likewise.
    std::optional<bool> skin;            // --skin on|off: skin and eyes shading, likewise.
    std::optional<bool> wet_characters;  // --wet-characters on|off: characters wet in the rain, likewise.
    std::optional<bool> floor_reflections; // --floor-reflections on|off: polished floors mirroring, likewise.
    std::optional<bool> lasting_blood;     // --lasting-blood on|off: pools under the dead, likewise.
    std::optional<bool> dust;              // --dust on|off: dust in the lamps' light indoors, likewise.
    std::optional<bool> smooth_lighting; // --smooth-lighting on|off: smooth lighting, likewise.
    std::optional<bool> soft_particles;  // --soft-particles on|off: soft particles, likewise.
    std::optional<bool> wind;            // --wind on|off: wind, likewise.
    std::optional<bool> wet_footsteps;   // --wet-footsteps on|off: wet footprints and splashes, likewise.
    std::optional<bool> realistic_glass; // --realistic-glass on|off: realistic glass, likewise.
    bool hud = true; // false: --no-hud.
    bool dialogue_npc_lines = false; // --dialogue-npc-lines: always show the NPC's line (the original's option).
    std::optional<std::string> sheet; // --sheet [sheet|info|quests]: open the character screen at that tab.
    std::optional<glm::vec2> point;   // --point X,Y: the character screen's pointer there (screenshots).
    std::vector<glm::vec2> sheet_clicks; // --sheet-clicks X,Y;X,Y: clicks on the character screen, one a frame.
    bool inventory = false;           // --inventory: open the inventory.
    bool menu = false;                // --menu: open the main menu over the game.
    std::optional<std::string> barter; // --barter VENDOR: barter with a vendor (vendors.txt) at story stage 0.
    std::optional<std::string> talk;   // --talk NAME: start talking with that NPC once the map runs.
    std::optional<std::string> computer; // --use NAME (--computer): use that computer, keypad or container once the map runs.
    std::vector<int> picks;            // --pick N[,N...]: then choose those replies (1-based).
};

Options parse_args(int argc, char** argv) {
    Options o;
    if (const char* env = std::getenv("OPENBL_GAME_DIR"); env && *env) {
        o.game_dir = env;
    }
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) {
                throw std::runtime_error("missing value for " + a + "\n" + kUsage);
            }
            return argv[++i];
        };
        if (a == "--game") {
            o.game_dir = next();
        } else if (a == "--mod") {
            o.mods.push_back(next());
        } else if (a == "--mod-set") {
            o.mod_set = next();
            if (!vfs::valid_set_name(*o.mod_set)) {
                throw std::runtime_error("--mod-set: a name of letters, digits, spaces, '-', '_' and '.'");
            }
        } else if (a == "--show") {
            o.shown.push_back(next());
            o.characters_options.shown.push_back(o.shown.back());
        } else if (a == "--give") {
            o.gives.push_back(next());
        } else if (a == "--walk") {
            o.walk = true;
        } else if (a == "--third-person") {
            o.third_person = true;
        } else if (a == "--turn") {
            o.turn = std::stof(next());

        } else if (a == "--wheel") {
            std::stringstream list(next());
            for (std::string t; std::getline(list, t, ',');) {
                o.wheel.push_back(static_cast<float>(std::atof(t.c_str())));
            }
        } else if (a == "--click") {
            std::stringstream list(next());
            for (std::string t; std::getline(list, t, ',');) {
                o.clicks.push_back(static_cast<float>(std::atof(t.c_str())));
            }
        } else if (a == "--use") {
            std::stringstream list(next());
            for (std::string t; std::getline(list, t, ',');) {
                o.uses.push_back(static_cast<float>(std::atof(t.c_str())));
            }
        } else if (a == "--hold") {
            const std::string keys = next();
            std::size_t at = 0;
            while (at <= keys.size()) {
                const std::size_t comma = std::min(keys.find(',', at), keys.size());
                std::string name = keys.substr(at, comma - at);
                float from = 0.0f, until = 1e30f;
                if (const auto at_sign = name.find('@'); at_sign != std::string::npos) {
                    from = static_cast<float>(std::atof(name.c_str() + at_sign + 1));
                    if (const auto dash = name.find('-', at_sign + 1); dash != std::string::npos) {
                        until = static_cast<float>(std::atof(name.c_str() + dash + 1));
                    }
                    name.resize(at_sign);
                }
                using platform::Key;
                const std::pair<const char*, Key> names[] = {{"W", Key::W},         {"A", Key::A},       {"S", Key::S},
                                                             {"D", Key::D},         {"E", Key::E},       {"Z", Key::Z},
                                                             {"Space", Key::Space}, {"Ctrl", Key::Ctrl}, {"Shift", Key::Shift},
                                                             {"Tab", Key::Tab},     {"F1", Key::F1},       {"F2", Key::F2},     {"F3", Key::F3},
                                                             {"R", Key::R},         {"F", Key::F},       {"I", Key::I},
                                                             {"1", Key::Num1},      {"2", Key::Num2},    {"3", Key::Num3},
                                                             {"4", Key::Num4},      {"5", Key::Num5}};
                const auto it = std::find_if(std::begin(names), std::end(names),
                                             [&](const auto& n) { return formats::iequals(n.first, name); });
                if (it == std::end(names)) {
                    o.held.push_back({Key::Count, from, until, name}); // By the original's key name.
                } else {
                    o.held.push_back({it->second, from, until});
                }
                at = comma + 1;
            }
        } else if (a == "--clan") {
            o.clan = next();
        } else if (a == "--female") {
            o.female = true;
        } else if (a == "--input") {
            o.inputs.push_back(next());
        } else if (a == "--discipline") {
            o.disciplines.push_back(next());
        } else if (a == "--hurt") {
            o.hurts.push_back(next());
        } else if (a == "--hurt-npc") {
            o.npc_hurts.push_back(next());
        } else if (a == "--zombie-grab") {
            o.zombie_grab = static_cast<float>(std::atof(next().c_str()));
        } else if (a == "--python") {
            o.python.push_back(next());
        } else if (a == "-console" || a == "--console" || a == "-toconsole") {
            o.console = 2;
        } else if (a == "-dev") {
            o.console = std::max(o.console, 1);
            o.developer = true;
        } else if (a == "--console-line") {
            o.console_lines.push_back(next());
        } else if (a == "--console-entry") {
            o.console_entry = next();
        } else if (a == "--flex") {
            const std::string spec = next();
            const auto eq = spec.find('=');
            o.characters_options.flex_controllers.emplace_back(spec.substr(0, eq),
                                                              eq == std::string::npos ? 1.0f : std::stof(spec.substr(eq + 1)));
        } else if (a == "--npc-sequence") {
            o.characters_options.sequence = next();
        } else if (a == "--pose") {
            const std::string spec = next();
            const auto eq = spec.find('=');
            if (eq == std::string::npos) {
                throw std::runtime_error("--pose expects NAME=VALUE");
            }
            o.characters_options.pose_parameters.emplace_back(spec.substr(0, eq), std::stof(spec.substr(eq + 1)));
        } else if (a == "--map") {
            o.map = next();
        } else if (a == "--load") {
            o.load = std::filesystem::path(next());
        } else if (a == "--save-dir") {
            o.save_dir = std::filesystem::path(next());
        } else if (a == "--user-dir") {
            o.user_dir = std::filesystem::path(next());
        } else if (a == "--save") {
            o.save_to = std::filesystem::path(next());
        } else if (a == "--load-menu") {
            o.load_menu = true;
        } else if (a == "--save-menu") {
            o.save_menu = true;
        } else if (a == "--confirm") {
            o.confirm = next();
        } else if (a == "--menu-clicks") {
            std::istringstream list(next());
            for (std::string p; std::getline(list, p, ';');) {
                const auto comma = p.find(',');
                o.menu_clicks.emplace_back(std::stof(p.substr(0, comma)), std::stof(p.substr(comma + 1)));
            }
        } else if (a == "--menu-text") {
            o.menu_text = next();
        } else if (a == "--create") {
            o.create = true;
        } else if (a == "--accept") {
            o.accept = next();
        } else if (a == "--wizard-picks") {
            std::stringstream list(next());
            for (std::string n; std::getline(list, n, ',');) {
                o.wizard_picks.push_back(std::stoi(n));
            }
        } else if (a == "--options") {
            o.options_menu = next();
        } else if (a == "--pos") {
            glm::vec3 p;
            p.x = std::stof(next());
            p.y = std::stof(next());
            p.z = std::stof(next());
            o.position = p;
        } else if (a == "--angles") {
            glm::vec2 v;
            v.x = std::stof(next());
            v.y = std::stof(next());
            o.angles = v;
        } else if (a == "--fov") {
            o.fov = std::stof(next());
            o.fov_given = true;
        } else if (a == "--size") {
            const std::string size = next();
            const auto x = size.find('x');
            if (x == std::string::npos) {
                throw std::runtime_error("--size expects WIDTHxHEIGHT");
            }
            o.width = static_cast<std::uint32_t>(std::stoul(size.substr(0, x)));
            o.height = static_cast<std::uint32_t>(std::stoul(size.substr(x + 1)));
            o.size_given = true;
        } else if (a == "--light-scale") {
            o.light_scale = std::stof(next());
        } else if (a == "--fullbright") {
            o.fullbright = true;
        } else if (a == "--no-fog") {
            o.fog = false;
        } else if (a == "--no-cloth") {
            o.characters_options.cloth = false;
        } else if (a == "--no-shadows") {
            o.characters_options.shadows = false;
        } else if (a == "--no-sprites") {
            o.sprites = false;
        } else if (a == "--no-ropes") {
            o.ropes = false;
        } else if (a == "--no-detail-props") {
            o.detail_props = false;
        } else if (a == "--no-cull") {
            o.cull = false;
        } else if (a == "--no-area-portals") {
            o.area_portals = false;
        } else if (a == "--no-prop-fade") {
            o.prop_fade = false;
        } else if (a == "--no-envmap") {
            o.envmaps = false;
        } else if (a == "--no-bump") {
            o.bumpmaps = false;
        } else if (a == "--no-water") {
            o.water = false;
        } else if (a == "--no-light-styles") {
            o.light_styles = false;
        } else if (a == "--no-props") {
            o.props = false;
        } else if (a == "--no-characters") {
            o.characters = false;
        } else if (a == "--screenshot") {
            o.screenshot = next();
        } else if (a == "--record-audio") {
            o.record_audio = next();
        } else if (a == "--shots") {
            o.shots = next();
        } else if (a == "--out") {
            o.shots_dir = next();
        } else if (a == "--frames") {
            o.frames = std::stoi(next());
        } else if (a == "--capture-at") {
            o.capture_at = std::stof(next());
        } else if (a == "--time") {
            o.time = std::stof(next());
        } else if (a == "--sequence") {
            o.sequence = std::stoi(next());
        } else if (a == "--fps") {
            o.sequence_fps = std::stof(next());
        } else if (a == "--validation") {
            o.validation = true;
        } else if (a == "--no-hud") {
            o.hud = false;
        } else if (a == "--dialogue-npc-lines") {
            o.dialogue_npc_lines = true;
        } else if (a == "--inventory") {
            o.inventory = true;
        } else if (a == "--menu") {
            o.menu = true;
        } else if (a == "--barter") {
            o.barter = next();
        } else if (a == "--sheet") {
            o.sheet = next();
        } else if (a == "--point") {
            const std::string p = next();
            const auto comma = p.find(',');
            o.point = glm::vec2(std::stof(p.substr(0, comma)), std::stof(p.substr(comma + 1)));
        } else if (a == "--sheet-clicks") {
            std::istringstream list(next());
            for (std::string p; std::getline(list, p, ';');) {
                const auto comma = p.find(',');
                o.sheet_clicks.emplace_back(std::stof(p.substr(0, comma)), std::stof(p.substr(comma + 1)));
            }
        } else if (a == "--talk") {
            o.talk = next();
        } else if (a == "--computer" || a == "--use") {
            o.computer = next();
        } else if (a == "--pick") {
            std::istringstream list(next());
            for (std::string n; std::getline(list, n, ',');) {
                o.picks.push_back(std::atoi(n.c_str()));
            }
        } else if (a == "--no-vsync") {
            o.vsync = false;
        } else if (a == "--msaa") {
            o.msaa = static_cast<std::uint32_t>(std::stoul(next()));
        } else if (a == "--cubemaps") {
            o.cubemaps = static_cast<std::uint32_t>(std::stoul(next()));
        } else if (a == "--bloom") {
            o.bloom = next() != "off";
        } else if (a == "--ao") {
            o.occlusion = next() != "off";
        } else if (a == "--shafts") {
            o.shafts = next() != "off";
        } else if (a == "--enhanced-rain") {
            o.enhanced_rain = next() != "off";
        } else if (a == "--tone-mapping") {
            o.tone_mapping = next() != "off";
        } else if (a == "--wet-reflections") {
            o.wet_reflections = next() != "off";
        } else if (a == "--puddles") {
            o.puddles = next() != "off";
        } else if (a == "--lamp-shadows") {
            o.lamp_shadows = next() != "off";
        } else if (a == "--skin") {
            o.skin = next() != "off";
        } else if (a == "--wet-characters") {
            o.wet_characters = next() != "off";
        } else if (a == "--floor-reflections") {
            o.floor_reflections = next() != "off";
        } else if (a == "--lasting-blood") {
            o.lasting_blood = next() != "off";
        } else if (a == "--dust") {
            o.dust = next() != "off";
        } else if (a == "--smooth-lighting") {
            o.smooth_lighting = next() != "off";
        } else if (a == "--soft-particles") {
            o.soft_particles = next() != "off";
        } else if (a == "--wind") {
            o.wind = next() != "off";
        } else if (a == "--wet-footsteps") {
            o.wet_footsteps = next() != "off";
        } else if (a == "--realistic-glass") {
            o.realistic_glass = next() != "off";
        } else if (a == "--enhanced-water") {
            o.enhanced_water = next() != "off";
        } else {
            throw std::runtime_error("unknown argument " + a + "\n" + kUsage);
        }
    }
    if ((o.map || o.load) && !o.game_dir) {
        throw std::runtime_error("--map and --load need game data: pass --game DIR or set OPENBL_GAME_DIR");
    }
    return o;
}

std::array<float, 16> to_array(const glm::mat4& m) {
    std::array<float, 16> out;
    std::memcpy(out.data(), glm::value_ptr(m), sizeof(out));
    return out;
}

// Moves a projection's near plane onto `plane` (view space; points with
// dot(plane, (p, 1)) >= 0 are kept) while keeping its far plane: oblique
// near-plane clipping (Lengyel), for depth 0..1. Used to draw only what is
// above or below a water surface.
glm::mat4 oblique_projection(glm::mat4 projection, const glm::vec4& plane) {
    const glm::mat4 inverse = glm::inverse(projection);
    const glm::vec4 clip_plane = glm::transpose(inverse) * plane;
    const glm::vec4 corner = inverse * glm::vec4(clip_plane.x >= 0 ? 1.0f : -1.0f, clip_plane.y >= 0 ? 1.0f : -1.0f, 1.0f, 1.0f);
    const glm::vec4 w_row(projection[0][3], projection[1][3], projection[2][3], projection[3][3]);
    const glm::vec4 z_row = plane * (glm::dot(w_row, corner) / glm::dot(plane, corner));
    for (int c = 0; c < 4; ++c) {
        projection[c][2] = z_row[c];
    }
    return projection;
}

// A world-space plane (normal, offset) in the space of `view`.
glm::vec4 plane_in_view(const glm::mat4& view, const glm::vec4& plane) {
    return glm::transpose(glm::inverse(view)) * plane;
}

// False if the box is certainly outside the view.
bool box_visible(const glm::mat4& view_projection, const std::array<float, 3>& lo, const std::array<float, 3>& hi) {
    std::array<int, 5> outside{}; // Left, right, top, bottom, behind.
    for (int i = 0; i < 8; ++i) {
        const glm::vec4 c = view_projection * glm::vec4(i & 1 ? hi[0] : lo[0], i & 2 ? hi[1] : lo[1], i & 4 ? hi[2] : lo[2], 1.0f);
        outside[0] += c.x < -c.w;
        outside[1] += c.x > c.w;
        outside[2] += c.y < -c.w;
        outside[3] += c.y > c.w;
        outside[4] += c.w <= 0.0f;
    }
    return std::find(outside.begin(), outside.end(), 8) == outside.end();
}

// The conversation under way, as the main loop knows it each frame: the NPC
// talked to (kNoEntity: none), the line it is on, whether its voice plays
// and how far, whether the player cut it short, and the line's
// choreography (its .vcd events).
struct Conversation {
    sim::EntityId npc = sim::kNoEntity;
    std::uint64_t line = 0;
    bool speaking = false;
    float voice_time = 0;
    bool cut = false;
    std::shared_ptr<const std::vector<formats::VcdEvent>> events;
    // What the NPC looks at instead of the player's eyes: where the camera
    // is heading, for a shot with DialogPOV (vampire.dll 0x1026b871).
    std::optional<formats::Vec3> look_at;

};

// The player's controls by their commands (docs/UI.md#options): held or
// pressed through any key bound to them (cfg/default.cfg's binds, then the
// user's config.cfg's). Set by main.
const game::Bindings* g_bindings = nullptr;
bool command_down(const platform::Input& input, std::string_view command) {
    if (g_bindings) {
        for (const std::string& k : g_bindings->keys(command)) {
            if (input.down(k)) {
                return true;
            }
        }
    }
    return false;
}
bool command_pressed(const platform::Input& input, std::string_view command) {
    if (g_bindings) {
        for (const std::string& k : g_bindings->keys(command)) {
            if (input.pressed(k)) {
                return true;
            }
        }
    }
    return false;
}

// A model shown in a UI panel (docs/UI.md#model-panels; client.dll's model
// panel, 0x1018b600): its model and activity, its turn, the panel's size in
// pixels, and the character screen's camera (offset and tilt, 0x1018bc90).
struct PanelRequest {
    std::string model, activity;
    float yaw = 0;
    std::uint32_t width = 0, height = 0;
    // Where it sits on the screen (pixels) and the screen's size: the offset
    // camera is a full-screen view cut to the panel.
    float x = 0, y = 0;
    int screen_width = 0, screen_height = 0;
    std::optional<std::array<float, 3>> offset;
    float tilt = 0;
};

class Scene {
public:
    virtual std::string footsteps_report() const { return {}; }
    virtual ~Scene() = default;
    virtual void draw(rhi::CommandList& cmd, const glm::mat4& projection, const glm::mat4& view,
                      const viewer::Camera& camera, float time) = 0;
    // draw() in three parts, for a scene whose drawing can run on the render
    // thread (docs/ARCHITECTURE.md, decision 7): advance() runs the
    // simulation on to `time`; update() hands the renderers what it holds
    // then; record() draws, reading nothing but the renderers and what
    // update() kept for it, so the next frame's advance() can run meanwhile.
    virtual bool records_apart() const { return false; }
    virtual void advance(float /*time*/) {}
    virtual void update(const glm::mat4& /*projection*/, const glm::mat4& /*view*/, const viewer::Camera&,
                        float /*time*/) {}
    virtual void record(rhi::CommandList&) {}
    // record() must run before the HUD is built (a model panel it shows).
    virtual bool record_first() const { return false; }
    // Walking: the player moves through the map's collision and carries the
    // camera; otherwise the camera flies freely.
    virtual bool walking() const { return false; }
    virtual void set_walking(bool, viewer::Camera&) {}
    // A character's facial flex controllers (lip-sync); empty: its own again.
    virtual void set_face(sim::EntityId, const std::map<std::string, float>&) {}
    // Choreographed scenes' faces (game::ChoreoScenes): those begun, those
    // over, and whether an actor's face is a scene's.
    virtual std::vector<game::ChoreoScenes::SceneFace> take_scene_faces() { return {}; }
    virtual std::vector<sim::EntityId> take_ended_scene_faces() { return {}; }
    virtual bool scene_face(sim::EntityId) const { return false; }
    // The AI state an NPC's face shows (game::state_face).
    virtual game::NpcFaceState face_state(sim::EntityId) const { return game::NpcFaceState::Idle; }
    // An expression a power put on its face (DisciplineVictims::expression),
    // over its disposition's and state's; empty for none.
    virtual std::string face_expression(sim::EntityId) const { return {}; }
    // The conversation now (before draw()): the NPC talked to moves as its
    // disposition and the line's choreography have it.
    virtual void converse(const Conversation&) {}
    // inven_holster (vampire.dll 0x100d5f10), as the shop's and the loot
    // window's opening ("dontunholster") and closing send it.
    virtual void holster_command(bool /*dont_unholster*/) {}
    // The zoom's fov let go once nothing zooms, walking or not.
    virtual void settle_zoom(viewer::Camera&) {}
    // The options' field of view (vertical, degrees): the camera's, or the
    // one a zoom lets go back to.
    virtual void set_player_fov(viewer::Camera& camera, float fov) { camera.fov = fov; }
    // An NPC saying its last line after the conversation (the line pressed
    // through): it does not fight until it has said it (footage of the Chang
    // brothers: the speaker's health bar comes up as his line ends).
    virtual void set_still_speaking(sim::EntityId) {}
    virtual void walk(const platform::Input&, viewer::Camera&, float) {}
    // The game moved to another map (a level change): the scene must be rebuilt.
    virtual bool map_changed() const { return false; }
    // Console lines the scripts ran (`ccmd`) since last asked, for the game
    // to carry out (createplayer: character creation).
    virtual std::vector<std::string> take_console() { return {}; }
    // The view drawn while walking (the eyes, or the third-person camera).
    virtual std::optional<game::CameraView> player_view() const { return std::nullopt; }
    // A computer's screen (docs/scripting/computers.md#the-screen): its
    // picture, RGBA and square, and where the screen is in the world (seen
    // from `viewer`'s side).
    virtual void set_screen(sim::EntityId, std::span<const std::uint8_t>, std::uint32_t) {}
    virtual std::optional<render::PropRenderer::ScreenRect> screen_rect(sim::EntityId, const glm::vec3&) const {
        return std::nullopt;
    }
    // At a computer's screen: nothing glows as usable meanwhile.
    virtual void set_at_computer(bool) {}
    // Whether the camera shot that has the view lets the view model be drawn
    // (game::ShotCamera::draws_view_model), before each draw; true with no
    // shot. Only the lockpick's view model, drawn at the view, asks.
    virtual void set_shot_view_model(bool) {}
    // A map's camera_cinematic has the view: whether it draws the player's
    // body (m_bDrawPlayer; client.dll 0x100a7a50 draws the player under a
    // camera only so); nullopt with none.
    virtual void set_shot_body(std::optional<bool>) {}
    // First or third person; kept over level changes.
    virtual bool third_person() const { return false; }
    virtual void set_third_person(bool) {}
    // The options' Auto Renew Disciplines (vdiscipline_allow_renewables).
    virtual void set_allow_renewables(bool) {}
    // The options as they stand (docs/UI.md#options), before each draw: Bump
    // Mapping, Shadows, Particles, Combat Effects, Geometric Detail.
    virtual void set_options(const game::Settings&) {}
    // The weapon menu open (the items it offers, the highlighted one, the
    // menu's emblem, the item in use); empty: none.
    virtual std::tuple<std::vector<std::string>, std::size_t, std::string, std::string> item_menu() const {
        return {};
    }
    // The gun readied (empty: none), the rounds in its magazine and its size.
    virtual std::tuple<std::string, int, int> readied_gun() const { return {}; }
    // The inventory's own buttons (docs/UI.md#inventory): Equip, Use, Drop.
    virtual void inventory_action(ui::Inventory::Request, const std::string&) {}
    // A hotkey pressed (vhotkey #N, keys 1 to 0): what slot `slot` holds
    // (docs/UI.md#hotkeys).
    virtual void run_hotkey(int) {}
    // What the Hotkeys window offers under Melee and Ranged Weapons.
    virtual std::pair<std::vector<ui::HotkeysWindow::Weapon>, std::vector<ui::HotkeysWindow::Weapon>> hotkey_weapons() const {
        return {};
    }
    // The melee weapon in hand (item_w_fists bare-handed); empty: not walking.
    virtual std::string wielded() const { return {}; }
    // The crosshair the item in hand shows (docs/UI.md#crosshair).
    virtual ui::Hud::Crosshair crosshair() const { return {}; }
    // The bosses whose health the HUD shows (docs/UI.md#boss-health-bars).
    virtual std::vector<game::BossBars::Bar> bosses() const { return {}; }
    // The damage numbers in the air now (docs/UI.md#damage-floaters).
    virtual std::vector<game::DamageFloaters::Drawn> floaters() const { return {}; }
    // A model panel to draw this frame (none: none), and its picture once drawn.
    virtual void set_panel(std::optional<PanelRequest>) {}
    virtual const rhi::Texture* panel_texture() const { return nullptr; }
    // The player's body model (the character screen's panel); empty: none.
    virtual std::string body_model() const { return {}; }
    // The player frenzying (docs/scripting/frenzy.md): the HUD's red view.
    virtual bool frenzying() const { return false; }
    virtual bool red_vision() const { return false; }
    virtual std::optional<ui::Hud::FeedReading> feed_reading() const { return std::nullopt; }
    virtual int frenzy_count() const { return 0; }
    // Held by a zombie: how much of the hold is left, 0 to 1.
    virtual std::optional<float> grab_left() const { return std::nullopt; }
    // An NPC the player could stealth kill now (the HUD's icon); kNoEntity: none.
    virtual sim::EntityId stealth_target() const { return sim::kNoEntity; }
    // A stealth kill's camera shot wanted now (its name); empty: none.
    virtual std::string stealth_shot() const { return {}; }
    // Infobar messages since the last call, for the HUD (docs/UI.md#messages).
    virtual std::vector<sim::World::InfobarMessage> take_infobars() { return {}; }
    // Rounds in the magazine of each gun the player has readied (by class).
    virtual std::map<std::string, int> magazines() const { return {}; }
    // Where a camera shot's point is, `npc` being the one talked to and
    // `named` the entity a Named point follows.
    virtual std::optional<game::ShotPlacement> shot_point(const formats::ShotPoint&, sim::EntityId,
                                                          sim::EntityId) const {
        return std::nullopt;
    }
};

// Nothing: no game is running (the main menu before one).
// A model in a UI panel (docs/UI.md#model-panels; client.dll's model panel,
// 0x1018b600), posed by `characters` and drawn into `target` (made again at
// the panel's size): the camera as MapScene's panels have it. False when
// nothing was drawn (no request, no model).
bool draw_model_panel(rhi::Device& device_, rhi::CommandList& cmd, render::CharacterRenderer& characters,
                  render::MaterialSystem& materials, float light_scale, bool envmaps, bool bumpmaps,
                  const std::optional<PanelRequest>& panel_, std::unique_ptr<rhi::RenderTarget>& panel_target_,
                  std::pair<std::uint32_t, std::uint32_t>& panel_size_, float time) {
render::CharacterRenderer* characters_ = &characters;
    if (!characters_ || !panel_ || panel_->model.empty() || panel_->width == 0 || panel_->height == 0) {
        characters_->set_panel_model(std::nullopt, time);
        return false;
    }
    characters_->set_panel_model(render::CharacterRenderer::PanelModel{panel_->model, panel_->activity, panel_->yaw},
                                 time);
    const auto bounds = characters_->panel_bounds();
    if (!bounds) {
        return false;
    }
    if (!panel_target_ || panel_size_ != std::pair{panel_->width, panel_->height}) {
        panel_target_ = device_.create_render_target(panel_->width, panel_->height);
        panel_size_ = {panel_->width, panel_->height};
    }
    const auto& [lo, hi] = *bounds;
    const glm::vec3 centre((lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f);
    // client.dll's CStudiomodelPanel::Paint (0x1018b5c0): the render bounds'
    // horizontal reach around the origin, r (twice the length of the larger
    // x and y extents; ties keep -min).
    const float ex = std::max(hi[0], -lo[0]), ey = std::max(hi[1], -lo[1]);
    const float r = 2.0f * std::sqrt(ex * ex + ey * ey);
    const auto wide = static_cast<int>(panel_->width), tall = static_cast<int>(panel_->height);
    // The D3DX matrices the material system builds (right-handed, looking
    // down -z, depth 0..1; column vectors, glm's [column][row]).
    const auto perspective_rh = [](float w, float h, float zn, float zf) {
        glm::mat4 m(0.0f);
        m[0][0] = 2.0f * zn / w;
        m[1][1] = 2.0f * zn / h;
        m[2][2] = zf / (zn - zf);
        m[2][3] = -1.0f;
        m[3][2] = zn * zf / (zn - zf);
        return m;
    };
    const auto off_centre_rh = [](float l, float rr, float b, float t, float zn, float zf) {
        glm::mat4 m(0.0f);
        m[0][0] = 2.0f * zn / (rr - l);
        m[1][1] = 2.0f * zn / (t - b);
        m[2][0] = (l + rr) / (rr - l);
        m[2][1] = (t + b) / (t - b);
        m[2][2] = zf / (zn - zf);
        m[2][3] = -1.0f;
        m[3][2] = zn * zf / (zn - zf);
        return m;
    };
    // glRotate's turns (the material system's Rotate: degrees, counter-clockwise).
    const auto rot = [](float degrees, float x, float y, float z) {
        return glm::rotate(glm::mat4(1.0f), glm::radians(degrees), glm::vec3(x, y, z));
    };
    glm::mat4 view(1.0f), projection;
    if (panel_->offset) {
        // The offset camera (0x1018b848; the character screen's
        // SetOffsetCamera(8, (32, -20, -190)), 0x10174063): a full-screen
        // view 40 degrees across (tan 20 over half the screen's width a
        // pixel), cut to the panel's rectangle, from (190, -32, 20) in the
        // model's space looking down -x, pitched up by the tilt; the box
        // sets only the near and far planes.
        const auto& o = *panel_->offset;
        const float a = glm::radians(panel_->tilt), sa = std::sin(a), ca = std::cos(a);
        float n, f;
        if (panel_->tilt > 0.0f) {
            n = -0.5f * r * ca - o[2] + sa * lo[2];
            f = 0.5f * r * ca - o[2] + sa * hi[2];
        } else {
            n = -0.5f * r * ca - o[2] - sa * hi[2];
            f = 0.5f * r * ca - o[2] - sa * lo[2];
        }
        const int hsw = std::max(panel_->screen_width / 2, 1), hsh = panel_->screen_height / 2;
        const float k = 0.3639702343f / static_cast<float>(hsw) * n; // tan 20 degrees.
        const float left = (static_cast<float>(static_cast<int>(panel_->x)) - static_cast<float>(hsw)) * k;
        const float bottom = static_cast<float>(hsh - static_cast<int>(panel_->y) - tall) * k;
        const float right = static_cast<float>(wide) * k + left;
        const float top = static_cast<float>(tall) * k + bottom;
        projection = off_centre_rh(left, right, bottom, top, n, f);
        view = rot(-panel_->tilt, 1, 0, 0) * glm::translate(glm::mat4(1.0f), glm::vec3(o[0], o[1], o[2])) *
               rot(-90.0f, 0, 1, 0) * rot(-90.0f, 1, 0, 0);
    } else {
        // The automatic framing (0x1018b6e6; the inventory's infomodel):
        // r, or the box's height stretched to the panel's shape where the
        // height is the limit, times modelpanel_scalar (1.2), seen through
        // modelpanel_fov (35) across from (D, 0, 0) at the model's origin.
        constexpr float kFov = 35.0f, kScalar = 1.2f;
        const float dz = hi[2] - lo[2];
        float w = r;
        if (r > 0.0f && dz > 0.0f && static_cast<float>(tall) / dz < static_cast<float>(wide) / r) {
            w = r * ((static_cast<float>(wide) / r) / (static_cast<float>(tall) / dz));
        }
        w *= kScalar;
        const float d = w / (2.0f * std::tan(glm::radians(kFov) * 0.5f));
        // The aspect is the panel's width over its height in whole
        // numbers, as the original divides them. *OpenBL's:* at least 1
        // (a panel taller than wide would give the original no picture).
        const float aspect = static_cast<float>(std::max(wide / std::max(tall, 1), 1));
        const float zn = std::max(d - r * 0.5f, 1.0f), zf = std::max(d + r * 0.5f, zn + 1.0f);
        const float pw = 2.0f * zn * std::tan(glm::radians(kFov) * 0.5f);
        projection = perspective_rh(pw, pw / aspect, zn, zf) * rot(-90.0f, 1, 0, 0) * rot(-90.0f, 0, 0, 1) *
                     glm::translate(glm::mat4(1.0f), glm::vec3(-d, 0, 0));
    }
    for (int c = 0; c < 4; ++c) {
        projection[c][1] = -projection[c][1]; // Vulkan clip space has +Y down.
    }
    const glm::mat4 vp = projection * view;
    std::array<float, 16> m{};
    std::memcpy(m.data(), glm::value_ptr(vp), sizeof(m));
    render::ModelLighting lighting;
    for (auto& face : lighting.cube.color) {
        face = {0.35f, 0.35f, 0.35f};
    }
    lighting.folded = lighting.cube;
    render::LocalLight& light = lighting.lights[0];
    light.type = render::LocalLight::Type::Point;
    light.position = {centre.x + 60.0f, centre.y + 30.0f, centre.z + 60.0f};
    light.color = {0.8f, 0.8f, 1.0f};
    light.attenuation = {1.0f, 0.0f, 0.0f};
    light.range = 200.0f;
    render::CharacterDrawSettings s{light_scale, false, &materials.params()};
    s.envmaps = envmaps;
    s.bumpmaps = bumpmaps;
    const float clear[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    cmd.begin_render_target(*panel_target_, clear);
    characters_->draw_panel(cmd, m, lighting, s);
    cmd.end_render_target();
    return true;
}

// No map (creation's sheet, before a game): nothing drawn but a UI panel's
// model, the creation's body on the sheet (docs/UI.md#model-panels), with a
// renderer of its own over the game's files, made when first asked.
class EmptyScene final : public Scene {
public:
    EmptyScene() = default;
    EmptyScene(rhi::Device& device, const vfs::GameFileSystem& files) : device_(&device), files_(&files) {}
    void draw(rhi::CommandList& cmd, const glm::mat4&, const glm::mat4&, const viewer::Camera&, float time) override {
        drawn_ = false;
        if (!device_ || !files_ || !panel_ || panel_->model.empty()) {
            return;
        }
        if (!characters_) {
            assets_ = std::make_unique<render::AssetSource>(*files_, nullptr);
            materials_ = std::make_unique<render::MaterialSystem>(*device_, *assets_);
            characters_ = std::make_unique<render::CharacterRenderer>(*device_, *materials_, *assets_, bsp_);
        }
        drawn_ = draw_model_panel(*device_, cmd, *characters_, *materials_, 1.0f, true, true, panel_, target_, size_, time);
    }
    void set_panel(std::optional<PanelRequest> panel) override { panel_ = std::move(panel); }
    const rhi::Texture* panel_texture() const override { return drawn_ && target_ ? &target_->texture() : nullptr; }

private:
    rhi::Device* device_ = nullptr;
    const vfs::GameFileSystem* files_ = nullptr;
    formats::BspFile bsp_; // None: the panel's model stands nowhere.
    std::unique_ptr<render::AssetSource> assets_;
    std::unique_ptr<render::MaterialSystem> materials_;
    std::unique_ptr<render::CharacterRenderer> characters_;
    std::optional<PanelRequest> panel_;
    std::unique_ptr<rhi::RenderTarget> target_;
    std::pair<std::uint32_t, std::uint32_t> size_{};
    bool drawn_ = false;
};

// --- Test cube -------------------------------------------------------------

class CubeScene final : public Scene {
public:
    CubeScene(rhi::Device& device, const vfs::GameFileSystem* gfs) {
        if (gfs) {
            const render::AssetSource assets(*gfs);
            if (auto tth = assets.read("materials/brick/bradwllb.tth")) {
                const auto ttz = assets.read("materials/brick/bradwllb.ttz");
                auto vtf = formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz)) : std::nullopt);
                texture_ = render::upload_vtf(device, formats::VtfTexture::parse(std::move(vtf.data)));
            }
        }
        if (!texture_) {
            std::cout << "game data not available; using a checkerboard texture\n";
            texture_ = render::create_checker_texture(device);
        }
        std::vector<Vertex> vertices;
        const glm::vec3 normals[6] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        for (const glm::vec3& n : normals) {
            const glm::vec3 up = std::abs(n.z) > 0.5f ? glm::vec3(0, 1, 0) : glm::vec3(0, 0, 1);
            const glm::vec3 right = glm::cross(up, n);
            const auto base = static_cast<std::uint32_t>(vertices.size());
            const float corners[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            for (const auto& c : corners) {
                const glm::vec3 p = (n + right * c[0] + up * c[1]) * 64.0f + glm::vec3(0, 0, 64);
                vertices.push_back({{p.x, p.y, p.z}, {(c[0] + 1) * 0.5f, 1.0f - (c[1] + 1) * 0.5f}});
            }
            indices_.insert(indices_.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
        }
        vbuf_ = device.create_buffer({vertices.size() * sizeof(Vertex), rhi::BufferUsage::Vertex},
                                     std::as_bytes(std::span(vertices)));
        ibuf_ = device.create_buffer({indices_.size() * sizeof(std::uint32_t), rhi::BufferUsage::Index},
                                     std::as_bytes(std::span(indices_)));
        rhi::PipelineDesc pd;
        pd.vertex.spirv = openbl_textured_vs;
        pd.pixel.spirv = openbl_textured_ps;
        pd.vertex_stride = sizeof(Vertex);
        pd.attributes = {{0, rhi::Format::RGB32_Float, 0}, {1, rhi::Format::RG32_Float, 12}};
        pd.cull = rhi::CullMode::None;
        pipeline_ = device.create_pipeline(pd);
        sampler_ = device.create_sampler({});
        const rhi::Texture* textures[] = {texture_.get()};
        bind_group_ = device.create_bind_group(*pipeline_, *sampler_, textures);
    }

    void draw(rhi::CommandList& cmd, const glm::mat4& projection, const glm::mat4& view, const viewer::Camera&,
              float) override {
        const glm::mat4 vp = projection * view;
        cmd.set_pipeline(*pipeline_);
        cmd.set_bind_group(*bind_group_);
        cmd.set_vertex_buffer(*vbuf_);
        cmd.set_index_buffer(*ibuf_);
        cmd.push_constants(&vp, sizeof(vp));
        cmd.draw_indexed(static_cast<std::uint32_t>(indices_.size()));
    }

private:
    struct Vertex {
        float position[3];
        float uv[2];
    };
    std::vector<std::uint32_t> indices_;
    std::unique_ptr<rhi::Texture> texture_;
    std::unique_ptr<rhi::Buffer> vbuf_, ibuf_;
    std::unique_ptr<rhi::Pipeline> pipeline_;
    std::unique_ptr<rhi::Sampler> sampler_;
    std::unique_ptr<rhi::BindGroup> bind_group_;
};

// --- Map --------------------------------------------------------------------

class MapScene final : public Scene {
public:
    // Draws the session's current map. `first`: the map the viewer started on
    // (--show and --input apply to it).
    // `cubemap_size`: the map's cubemaps drawn from it at that size as it
    // starts (render::MaterialSystem::set_cubemap_size); 0 keeps them as stored.
    MapScene(rhi::Device& device, const vfs::GameFileSystem& gfs, game::Session& session, const Options& options,
             bool first, std::uint32_t cubemap_size)
        : settings_{options.light_scale, options.fullbright, {}, 0.0f, options.light_styles}, device_(device),
          gfs_(gfs), bsp_(session.bsp()), session_(session) {
        session_.set_walk_ups(true); // NPCs walk up to talk: this scene walks them.
        const std::string path = "maps/" + session.map() + ".bsp";
        const auto start = std::chrono::steady_clock::now();
        // The map's buffers and textures are waited for together, at the end.
        std::optional<rhi::UploadBatch> uploads(std::in_place, device);
        light_styles_.emplace(bsp_);
        pak_ = std::make_unique<formats::ZipArchive>(bsp_.pakfile);
        assets_ = std::make_unique<render::AssetSource>(gfs, pak_.get());
        materials_ = std::make_unique<render::MaterialSystem>(device, *assets_);
        // Cubemaps for environment maps (docs/RENDERING.md), made to be drawn
        // again from the map in its first frame (OpenBL's).
        materials_->set_cubemap_size(cubemap_size);
        materials_->set_map(std::filesystem::path(path).stem().string(), bsp_.cubemaps);
        if (cubemap_size && !bsp_.cubemaps.empty()) {
            cubemap_target_ = device.create_render_target(cubemap_size, cubemap_size, kCubemapSamples);
            cubemaps_pending_ = true;
        }
        // What the renderers below load, read on every thread first.
        materials_->prefetch(render::map_material_names(*assets_, bsp_));
        world_ = std::make_unique<render::WorldRenderer>(device, *materials_, bsp_, options.shown);
        world_fog_ = render::Fog::from_entity(bsp_.entities.at(0));
        world_fog_.enabled = world_fog_.enabled && options.fog;
        water_targets_ = options.water;
        settings_.envmaps = options.envmaps;
        settings_.bumpmaps = options.bumpmaps;
        bump_option_ = options.bumpmaps;
        if (options.props) {
            props_ = std::make_unique<render::PropRenderer>(device, *materials_, *assets_, bsp_, options.shown);
        }
        if (options.characters) {
            characters_ = std::make_unique<render::CharacterRenderer>(device, *materials_, *assets_, bsp_, options.characters_options);
            if (props_) {
                characters_->set_shadow_receivers(props_->shadow_receivers());
            }
            const auto& c = characters_->stats();
            std::cout << "characters: " << c.instances << " instances of " << c.models << " models ("
                      << c.missing_models << " missing), " << c.without_sequence << " without an idle sequence, "
                      << c.with_cloth << " with cloth, " << c.with_envmap << " with envmaps, "
                      << c.styled_lighting << " lit by styled lights\n";
        }
        particles_ = std::make_unique<render::ParticleRenderer>(device, *assets_, bsp_, options.shown);
        // Particles' blood stains (vdecal) on the world, staying until the
        // map is loaded again as its other decals do.
        particles_->set_decal_handler([this](const std::string& material, const particles::Vec3& at,
                                             const particles::Vec3& normal) {
            if (world_) {
                world_->add_decal(material, {at[0], at[1], at[2]}, 4.0f, formats::Vec3{normal[0], normal[1], normal[2]});
            }
        });
        sprites_ = std::make_unique<render::SpriteRenderer>(device, *materials_, bsp_, options.shown);
        draw_sprites_ = options.sprites;
        if (options.detail_props) {
            detail_props_ = std::make_unique<render::DetailPropRenderer>(device, *materials_, *assets_, bsp_);
            const auto& d = detail_props_->stats();
            std::cout << "detail props: " << d.props << " (" << d.triangles << " triangles, " << d.missing_models
                      << " missing models)\n";
        }
        if (options.ropes) {
            ropes_ = std::make_unique<render::RopeRenderer>(device, *materials_, bsp_);
            beams_ = std::make_unique<render::BeamRenderer>(device, *materials_);
            std::cout << "ropes: " << ropes_->stats().ropes << " (" << ropes_->stats().missing_materials
                      << " with a missing material)\n";
        }
        // Breakable glass (docs/scripting/props.md#func_breakable_surf): its
        // shards, and the materials of its pieces and shards read now, not
        // as it first breaks.
        shards_ = std::make_unique<render::ShardRenderer>(device, *materials_);
        for (std::size_t i = 0; i < bsp_.entities.size(); ++i) {
            const auto c = bsp_.entities[i].find("classname");
            if (c != bsp_.entities[i].end() && c->second == "func_breakable_surf") {
                glass_ids_.push_back(static_cast<sim::EntityId>(i));
            }
        }
        if (!glass_ids_.empty()) {
            for (int t = 0; t <= game::GlassPiece::kSolidTexture; ++t) {
                materials_->material(game::glass_piece_material(t));
            }
            for (int m = 0; m < 4; ++m) {
                materials_->material(game::glass_shard_material(m));
            }
        }
        prop_fade_ = options.prop_fade;
        area_portals_ = options.area_portals;
        if (options.cull) {
            visibility_ = std::make_unique<formats::ViewVisibility>(bsp_);
            main_visibility_ = std::make_unique<formats::ViewVisibility>(bsp_);
            if (!options.area_portals) {
                for (const formats::BspAreaPortal& portal : bsp_.area_portals) {
                    visibility_->set_portal_open(portal.key, true);
                    main_visibility_->set_portal_open(portal.key, true);
                }
            }
        }
        std::cout << "sprites: " << sprites_->stats().sprites << " on, " << sprites_->stats().off << " off, "
                  << sprites_->stats().missing_materials << " with a missing material\n";
        std::cout << "particles: " << particles_->stats().systems << " active effects ("
                  << particles_->stats().volumes << " volumes, " << particles_->stats().following
                  << " following the viewer, " << particles_->stats().missing_definitions << " with a missing definition)\n";
        if (auto sky = bsp_.entities.at(0).find("skyname"); sky != bsp_.entities.at(0).end()) {
            try {
                sky_ = std::make_unique<render::SkyRenderer>(device, *materials_, sky->second);
            } catch (const std::exception& e) {
                std::cerr << "sky: " << e.what() << "\n";
            }
        }
        const auto& s = world_->stats();
        std::cout << path << ": " << s.faces << " faces, " << s.triangles << " triangles, " << s.batches
                  << " batches, lightmap " << s.lightmap_width << "x" << s.lightmap_height << ", "
                  << s.missing_materials << " missing materials, " << materials_->missing_textures()
                  << " missing textures, " << s.skipped_faces << " faces skipped, " << s.hidden_entities
                  << " hidden brush entities, " << s.monitors << " monitors, " << s.skybox_faces << " skybox faces, "
                  << s.water_planes << " water planes, " << s.dark_faces << " faces given no light\n";
        std::cout << "materials: " << materials_->proxy_materials() << " with proxies ("
                  << materials_->animated_materials() << " animated textures), " << materials_->params().size() - 1
                  << " with non-default colour or transform\n";
        if (props_) {
            const auto& p = props_->stats();
            std::cout << "props: " << p.instances << " instances of " << p.models << " models ("
                      << p.missing_models << " missing, " << p.triangles << " triangles), "
                      << p.generated_normals << " models with generated normals, " << p.posed_models
                      << " posed by their animation, " << p.styled_lighting
                      << " lit by styled lights; " << bsp_.world_lights.size()
                      << " world lights; " << p.decals << " decals on props, " << p.unplaced_decals
                      << " decals placed nowhere\n";
        }
        // The local server: the map's entities and their I/O. The renderers
        // draw what it reports (hidden entities, switchable light styles).
        // The game session runs the map, with its scripts and the player.
        simulation_ = &session.world();
        npc_combat_.reset(game::NavGraph::load(gfs_, session.map()));
        player_bolts_.clear();
        stuck_bolts_.clear();
        muzzle_shots_.clear();
        dynamic_lights_.clear();
        npc_reactions_.reset(npc_combat_.graph());
        patrols_.reset(npc_combat_.graph());
        rats_.reset(session.map());
        werewolf_.reset(session.map());
        tzimisce_.reset(session.map());
        tzimisce_headclaw_.reset(session.map());
        tzimisce_headclaw_.set_places(&npc_combat_.places());
        // (Their slow's particles are kept alive a moment at a time: left
        // behind, they end on their own.)
        slow_effects_.clear();
        projectile_models_.clear(); // (The prop renderer is the new map's.)
        piece_models_.clear();
        break_shards_.clear();
        break_clock_ = -1.0f;
        glass_hits_.clear();
        glass_debris_.clear();
        glass_sounds_.clear();
        broken_windows_.clear();
        footsteps_.clear();
        player_steps_.reset();
        copy_bodies_.clear(); // (And the character renderer.)
        flight_bodies_.clear();
        obfuscate_was_on_ = false;
        insight_ = {};
        insight_body_.reset();
        // (The creations' model events: game::Tzimisce and
        // game::TzimisceHeadClaw watch the map's anew.)
        npc_actions_.unwatch_events();
        places_.set_event_hint([this](sim::EntityId id) { return werewolf_.event_hint(id); });
        // Come to a place with holster_weapon, or gone from it: the weapon
        // looked at again (check_weapon; UpdateWeaponHolster, vampire.dll
        // 0x102ae310).
        places_.set_holster([this](sim::EntityId id, bool) {
            if (std::find(wielders_.begin(), wielders_.end(), id) != wielders_.end()) {
                check_weapon(id);
            }
        });
        weapon_states_.clear();
        holstered_.clear();
        places_.reset(npc_combat_.graph(), rats_.graph());
        patrols_.set_places(&places_); // Their stops at points.
        followers_.reset(npc_combat_.graph());
        npc_voices_.reset();
        npc_fires_.reset();
        comfort_.reset(npc_combat_.graph());
        fire_effects_.clear();
        pvs_cluster_ = -2;
        scripted_.reset(npc_combat_.graph());
        chang_.reset();
        bach_.reset();
        andrei_.reset();
        andrei_blood_.reset();
        andrei_blood_fx_.clear(); // (The map's particles are new.)
        zombies_.reset();
        crouchers_.reset();
        ming_xiao_.reset(session.map());
        ming_tentacles_.reset(session.map());
        ming_tentacles_.link(ming_xiao_);
        grab_view_held_ = false;
        boss_bars_.reset();
        floaters_.reset();
        floaters_drawn_.clear();
        npc_combat_.set_throws_elsewhere(true); // The brothers throw from their ledges (chang_).
        // An NPC the reactions turn or move (to a noise) is theirs to turn;
        // one a script holds that cannot be interrupted is the script's.
        npc_combat_.set_handled([this](sim::EntityId id) {
            return npc_reactions_.handling(id) || discipline_victims_.held(id) || scripted_.shielded(id);
        });
        // On its way to a power's death (Blood Boil's cauldron_death, the
        // suicides): no blow makes it flinch, dodge or block out of it.
        // Burning, its schedule has no interrupts: no blow moves it either
        // (SCHED_TROIKA_ONFIRE, docs/scripting/damage.md#catching-fire).
        npc_actions_.set_unmoved(
            [this](sim::EntityId id) { return discipline_victims_.doomed(id) || npc_fires_.burning(id); });
        // Fleeing, cowering or suspicious (NPC_STATE_FLEEING, _COWERING,
        // _CRIMINAL_SUSPICION): states whose mask refuses talk (CanTalk);
        // or held by a power, whose schedules set NO_DIALOG (0x80000 of
        // +0x14b8, which CanTalk tests: SCHED_TROIKA_D_MESMERIZE and the
        // other hits' and activities').
        simulation_->set_npc_refuses_talk([this](sim::EntityId id) {
            const auto s = npc_reactions_.state(id);
            return s == game::NpcReactions::State::Fleeing || s == game::NpcReactions::State::Cowering ||
                   s == game::NpcReactions::State::Suspicion || discipline_victims_.held(id) ||
                   comfort_.comforting(id); // SCHED_TROIKA_COMFORT sets NO_DIALOG.
        });
        // The same schedules set D_IS_BUSY (IsBusyWithDiscipline), which
        // also drops a StartPlayerDialog sent the victim.
        simulation_->set_npc_busy_with_discipline([this](sim::EntityId id) { return discipline_victims_.held(id); });
        // Held by a power (entranced, choking), it does not fight either; nor
        // one fed on, the grapple its schedule till the release.
        npc_combat_.set_busy([this](sim::EntityId id) {
            // The stealth kill's victim finds no one: it is already dying.
            // A boss changing shape stands through it (its schedule has no
            // interrupts: SCHED_VSABBATLEADER_TRANSFORM_TO_BEAST).
            const auto* npc = dynamic_cast<const sim::Npc*>(simulation_->entity(id));
            const sim::Player* p = simulation_->player();
            return chang_.busy(id) || bach_.busy(id) || andrei_.busy(id) || andrei_blood_.busy(id) || still_speaking_ == id ||
                   discipline_victims_.held(id) || stealth_kill_.victim() == id || feed_animation_.victim() == id ||
                   (p && p->feeding() == id) || npc_fires_.burning(id) ||
                   (npc && npc->transform_start() >= 0) || crouchers_.driving(id);
        });
        // Andrei's beast and the Chang brothers pick their own schedules
        // first at the end of each of the melee's
        // (docs/scripting/andrei.md#his-choice, chang_brothers.md#who-does-what).
        npc_combat_.set_chooser([this](sim::EntityId id) {
            sim::Player* p = simulation_->player();
            if (!p) {
                return false;
            }
            return andrei_.choose(*simulation_, npc_actions_, npc_combat_, *p, id, fight_clock_, melee_rng_) ||
                   chang_.choose(*simulation_, npc_actions_, npc_combat_, *p, id, fight_clock_) ||
                   bach_.choose(*simulation_, npc_actions_, npc_combat_, id, fight_clock_);
        });
        // Bach without his MOVE_GROUND (docs/scripting/bach.md#where-he-stands).
        npc_combat_.set_rooted([this](sim::EntityId id) { return bach_.rooted(*simulation_, id); });
        // Nor does the NPC talked to, one held, or one in a script react to
        // what it hears.
        npc_reactions_.set_skip([this](sim::EntityId id) {
            const sim::Player* p = simulation_->player();
            return talking(id) || (p && p->feeding() == id) || feed_animation_.victim() == id ||
                   stealth_kill_.victim() == id || discipline_victims_.held(id) ||
                   discipline_victims_.possessed(id) || scripted_.possessed(id) || choreo_.held(id) ||
                   andrei_blood_.busy(id) || crouchers_.driving(id) || npc_fires_.burning(id);
        });
        // NPCs fighting, talking, fed on, being killed or held by a power do
        // not react to the player's acts; nor those in a script that cannot
        // be interrupted.
        simulation_->reactions().set_busy([this](sim::EntityId id) {
            const sim::Player* p = simulation_->player();
            return npc_combat_.fighting(id) || talking(id) || (p && p->feeding() == id) ||
                   feed_animation_.victim() == id || stealth_kill_.victim() == id ||
                   discipline_victims_.held(id) || discipline_victims_.possessed(id) ||
                   scripted_.shielded(id) || andrei_blood_.busy(id) || crouchers_.driving(id) ||
                   npc_fires_.burning(id);
        });
        // A scripted_sequence that does not override takes no NPC that
        // fights, flees, talks or is held (CanPlaySequence).
        simulation_->set_npc_busy([this](sim::EntityId id) { return taken_from_scripts(id); });
        // Models the scripts or a loaded game changed from the map's (the
        // Embrace's sire and stakers, dressed by the player's clan as the
        // map starts), before the weapons are put in their hands.
        for (sim::EntityId id = 0; id < bsp_.entities.size() && id < simulation_->entity_count(); ++id) {
            const auto it = bsp_.entities[id].find("model");
            const std::string_view now = simulation_->entity(id)->value("model");
            if (it != bsp_.entities[id].end() && !now.empty() &&
                formats::normalize_game_path(std::string(now)) != formats::normalize_game_path(it->second)) {
                apply_model(id);
            }
        }
        for (const sim::EntityId id : simulation_->take_model_changes()) {
            apply_model(id);
        }
        arm_npcs();
        dying_.clear();
        burnings_waiting_.clear();
        ragdolls_.clear();
        blood_pools_.clear(); // The map's world, and its decals, made anew.
        bleeders_.clear();
        for (const std::uint64_t key : blood_marks_.clear()) {
            if (characters_) {
                characters_->set_decal_opacity(key, 0.0f);
            }
        }
        fed_on_ = sim::kNoEntity;
        shape_changes_.clear();
        items_drawn_ = 0;
        // The maps' ragdolls (prop_ragdoll), falling limp from where the map
        // places them as it starts, seen or not (hidden ones lie where they
        // fell when shown).
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            if (const sim::Entity* e = simulation_->entity(id); e && !e->removed() && e->classname() == "prop_ragdoll") {
                start_prop_ragdoll(id);
            }
        }
        // A loaded game: the dead lie where they fell (their ragdolls, once
        // posed), their dropped weapons out of their hands.
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            const sim::Entity* e = simulation_->entity(id);
            const sim::Character* c = e && sim::npc_character_class(e->classname()) ? simulation_->character(id) : nullptr;
            if (!c || !sim::dead(*c) || e->removed() || e->hidden()) {
                continue;
            }
            dying_[id] = {0.0f, 0.0f, 0.0f};
            if (characters_ && e->number("cantdropweapons") == 0) {
                characters_->set_weapon(static_cast<std::int32_t>(id), {});
            }
            note_bleeding(id, 0.0f, true); // Its pool spread already.
        }
        if (first && options.third_person) {
            camera_mode_.set_third_person(true);
            third_person_.settle(true);
        }
        if (!first) {
            simulation_clock_.reset(); // Its clock carries on from the scene's.
        }
        for (const std::string& target : first ? options.shown : std::vector<std::string>{}) {
            simulation_->queue_input(target, "ScriptUnhide", "", 0.0, sim::kNoEntity, sim::kNoEntity);
        }
        for (const std::string& item : first ? options.gives : std::vector<std::string>{}) {
            if (sim::Player* p = simulation_->player(); p && p->character()) {
                ++p->character()->items[item];
            }
        }
        for (const std::string& spec : first ? options.inputs : std::vector<std::string>{}) {
            // As an output's fields: target, input, parameter, delay.
            if (spec.find(',') == std::string::npos) {
                throw std::runtime_error("--input expects TARGET,INPUT[,PARAM[,DELAY]]");
            }
            const std::size_t c1 = spec.find(',');
            const std::size_t c2 = spec.find(',', c1 + 1);
            const std::size_t c3 = c2 == std::string::npos ? c2 : spec.find(',', c2 + 1);
            const std::string target = spec.substr(0, c1);
            const std::string input = spec.substr(c1 + 1, c2 == std::string::npos ? c2 : c2 - c1 - 1);
            const std::string param = c2 == std::string::npos ? "" : spec.substr(c2 + 1, c3 == std::string::npos ? c3 : c3 - c2 - 1);
            const double delay = c3 == std::string::npos ? 0.0 : std::atof(spec.c_str() + c3 + 1);
            simulation_->queue_input(target, input, param, delay, sim::kNoEntity, sim::kNoEntity);
        }
        for (const std::string& spec : first ? options.disciplines : std::vector<std::string>{}) {
            sim::Character* c = simulation_->player() ? simulation_->player()->character() : nullptr;
            const auto comma = spec.find(',');
            const std::string name = spec.substr(0, comma);
            const int level = comma == std::string::npos ? 0 : std::atoi(spec.c_str() + comma + 1);
            // A level above the character's rating raises the rating first
            // (the viewer's, to look at any level).
            if (c && level > c->current(name)) {
                c->set(name, level);
            }
            const auto a = c ? sim::activate_discipline(*c, name, level) : sim::Activation::Unknown;
            std::cout << "discipline " << name << ": "
                      << (sim::activation_message(a).empty() ? std::string_view("on") : sim::activation_message(a)) << "\n";
        }
        npc_hurts_ = first ? options.npc_hurts : std::vector<std::string>{};
        zombie_grab_at_ = first ? options.zombie_grab : -1.0f;
        player_hurts_.clear();
        for (const std::string& spec : first ? options.hurts : std::vector<std::string>{}) {
            const auto comma = spec.find(',');
            if (comma != std::string::npos && spec.find(',', comma + 1) != std::string::npos) {
                player_hurts_.push_back(spec); // At its time (update_npcs).
            } else if (sim::Player* player = simulation_->player()) {
                const int bits = comma == std::string::npos ? 0 : std::atoi(spec.c_str() + comma + 1);
                const int taken = player->hurt(*simulation_, static_cast<float>(std::atof(spec.c_str())), bits);
                std::cout << "hurt: " << taken << " taken\n";
            }
        }
        for (const std::string& statement : first ? options.python : std::vector<std::string>{}) {
            simulation_->queue_script(statement, 0.0, {sim::kNoEntity, sim::kNoEntity});
        }
        simulation_->advance(0.0);
        const auto& st = simulation_->stats();
        std::size_t generic = 0;
        for (const auto& [cls, n] : st.generic_classes) {
            generic += n;
        }
        std::cout << "simulation: " << st.entities << " entities (" << generic << " of "
                  << st.generic_classes.size() << " classes without behaviour yet), " << st.outputs << " outputs\n";
        materials_->end_prefetch();
        uploads.reset();
        std::cout << "loaded in " << std::chrono::duration<float>(std::chrono::steady_clock::now() - start).count()
                  << " s\n";
    }

    bool walking() const override { return walking_; }
    void set_screen(sim::EntityId id, std::span<const std::uint8_t> rgba, std::uint32_t size) override {
        if (props_) {
            props_->set_screen(static_cast<std::int32_t>(id), rgba, size);
        }
    }
    std::optional<render::PropRenderer::ScreenRect> screen_rect(sim::EntityId id, const glm::vec3& viewer) const override {
        return props_ ? props_->screen_rect(static_cast<std::int32_t>(id), {viewer.x, viewer.y, viewer.z}) : std::nullopt;
    }
    void set_at_computer(bool at) override { at_computer_ = at; }
    void set_shot_view_model(bool shown) override { shot_view_model_ = shown; }
    void set_shot_body(std::optional<bool> drawn) override { shot_body_ = drawn; }
    bool map_changed() const override { return map_changed_; }
    std::vector<std::string> take_console() override { return std::exchange(console_, {}); }
    std::optional<game::CameraView> player_view() const override {
        if (!walking_ || !player_view_) {
            return std::nullopt;
        }
        // The view goes with a player moved since it was last placed (a
        // scene's controller NPC put on a mark during a conversation): the
        // cut back from the conversation's camera lands where the player is.
        game::CameraView view = *player_view_;
        if (const sim::Player* player = simulation_->player()) {
            const formats::Vec3 feet = player->feet();
            for (std::size_t i = 0; i < 3; ++i) {
                view.position[i] += feet[i] - player_view_feet_[i];
            }
        }
        return view;
    }
    bool third_person() const override { return camera_mode_.third_person(); }
    void set_allow_renewables(bool on) override { simulation_->set_allow_renewables(on); }
    // Bump Mapping at once (OpenBL's: the original's takes effect when the
    // game next starts, mat_bumpmap being read then), Shadows, and Combat
    // Effects (cl_v_combat_effects; the combat decals go at once): handed to
    // the renderers by update().
    void set_options(const game::Settings& s) override {
        options_ = s;
        particle_scale_ = std::clamp(s.particles, 0.2f, 1.0f);
        // Geometric Detail: below High, StudioRender's LOD choice with its
        // factor; at High, LOD 0 everywhere (OpenBL's).
        lod_view_.factor = game::lod_scale(s);
        lod_view_.enabled = s.geometric_detail < 5.0f;
        combat_effects_ = s.combat_effects;
    }
    void set_third_person(bool on) override {
        camera_mode_.set_third_person(on);
        third_person_.settle(on);
    }

    std::vector<game::ChoreoScenes::SceneFace> take_scene_faces() override { return choreo_.take_faces(); }
    std::vector<sim::EntityId> take_ended_scene_faces() override { return choreo_.take_ended(); }
    bool scene_face(sim::EntityId id) const override { return choreo_.scene_face(id); }
    // NPC_STATE as the fights and reactions have it: COMBAT while engaged and
    // HUNTING while out of sight; FLEEING and COWERING; CRIMINAL_SUSPICION;
    // ALERT for a noise turned to, looked into or looked about. *OpenBL's:*
    // a zone's act looked into (COND_INVESTIGATE_LEVEL) counts as ALERT;
    // its state was not traced.
    std::string face_expression(sim::EntityId id) const override {
        return std::string(discipline_victims_.expression(id, simulation_->time()));
    }
    game::NpcFaceState face_state(sim::EntityId id) const override {
        if (npc_combat_.hunting(id)) {
            return game::NpcFaceState::Hunting;
        }
        if (npc_combat_.fighting(id)) {
            return game::NpcFaceState::Combat;
        }
        switch (npc_reactions_.state(id)) {
        case game::NpcReactions::State::Fleeing:
        case game::NpcReactions::State::Cowering:
            return game::NpcFaceState::Fleeing;
        case game::NpcReactions::State::Suspicion:
        case game::NpcReactions::State::Investigating:
        case game::NpcReactions::State::Alert:
        case game::NpcReactions::State::LookAround:
            return game::NpcFaceState::Alert;
        case game::NpcReactions::State::None:
            break;
        }
        return game::NpcFaceState::Idle;
    }
    // Kept for update() to hand the renderer, in the order given: the game's
    // loop moves a speaker's mouth each frame, and the main thread would
    // otherwise wait for the drawing every time (render_thread.hpp). A face
    // given twice running, or two none, is the last one alone, as the
    // renderer's set_face has it.
    void set_face(sim::EntityId id, const std::map<std::string, float>& controllers) override {
        const auto last = std::find_if(pending_faces_.rbegin(), pending_faces_.rend(),
                                       [&](const auto& f) { return f.first == id; });
        if (last != pending_faces_.rend() && last->second.empty() == controllers.empty()) {
            last->second = controllers;
        } else {
            pending_faces_.emplace_back(id, controllers);
        }
    }

    void converse(const Conversation& c) override {
        const bool was = conversation_.npc != sim::kNoEntity, is = c.npc != sim::kNoEntity;
        conversation_ = c;
        if (is && !was) {
            talk_began();
        } else if (was && !is) {
            talk_ended();
        }
    }
    // A conversation's start (the player's, vampire.dll 0x10178280, for
    // every one, whoever begins it) takes the empty hands (SelectItem
    // item_w_unarmed): the gun is holstered and its zoom let go (the ranged
    // Holster, 0x10239d10). What was in hand comes back as it ends
    // (0x10178400: SelectLastItem, 0x10170b50) when its class sets the
    // weapon's +0x870: the guns' (0x10238070) and the melee weapons' and
    // fists' (0x103e9ac0) do, the empty hands' (0x103f53f0) do not.
    void talk_began() {
        talk_take_back_ = in_hand().first != 0;
        put_away();
    }
    void talk_ended() {
        if (!std::exchange(talk_take_back_, false)) {
            return;
        }
        if (sim::Player* p = simulation_->player()) {
            select_last_item(*p);
        }
    }
    // SelectLastItem (0x10170b50; lastinv): what was in hand before.
    void select_last_item(sim::Player& player) {
        const auto [kind, item] = last_held_;
        if (kind == 0) {
            put_away();
            return;
        }
        const sim::Character* c = player.character();
        if (const auto had = c ? c->items.find(item) : decltype(c->items.end()){}; !c || had == c->items.end() || had->second <= 0) {
            return; // Gone meanwhile.
        }
        hold(kind, item, player);
    }
    // inven_holster (0x100d5f10): a weapon in hand is put away (SelectItem
    // item_w_unarmed). With the empty hands, a flag left by an earlier
    // "dontunholster" (0x106e7e90) is cleared and nothing more; else the
    // command with no argument takes back the last weapon (SelectLastItem)
    // unless the player is busy (0x101681a0, not traced in full: OpenBL
    // never counts it busy), and "dontunholster" sets the flag. So a shop
    // or a loot window opened with a weapon in hand puts it away and gives
    // it back as it closes, and one opened with the empty hands leaves them.
    void holster_command(bool dont_unholster) override {
        sim::Player* player = simulation_->player();
        if (!player) {
            return;
        }
        if (in_hand().first != 0) {
            put_away();
            return;
        }
        if (std::exchange(holster_flag_, false)) {
            return;
        }
        if (dont_unholster) {
            holster_flag_ = true;
            return;
        }
        if (!busy()) {
            select_last_item(*player);
        }
    }
    // The player busy (0x101681a0), as far as OpenBL has the original's
    // states: something in use (+0x1040: a lock being picked, a sign being
    // read, a bomb being planted, a dance), or the view given to a camera or a
    // camera track (+0x19b4 with +0x1ec4, +0x19c0, +0x19cc). Not counted:
    // a script holding the player (+0xfe8), the controller NPC (+0x1db0,
    // unless it classifies as 3), a barter or loot window (+0x1eb8) and
    // the game rules' states (+0x49c 2, +0x4ac).
    bool busy() const {
        return simulation_->lockpicking() != sim::kNoEntity || simulation_->planting() != sim::kNoEntity ||
               simulation_->dancing() != sim::kNoEntity || simulation_->sign_in_use() != sim::kNoEntity ||
               simulation_->camera_override().has_value();
    }
    // The zoom's fov let go once the gun no longer zooms (put away, or the
    // zoom dropped), walking or not.
    void set_player_fov(viewer::Camera& camera, float fov) override {
        if (unzoomed_fov_ > 0.0f) {
            unzoomed_fov_ = fov; // Zoomed: the fov it lets go back to.
        } else {
            camera.fov = fov;
        }
    }
    void settle_zoom(viewer::Camera& camera) override {
        if (zoom_fov() == 0 && unzoomed_fov_ > 0.0f) {
            camera.fov = unzoomed_fov_;
            camera.degrees_per_pixel = unzoomed_dpp_;
            unzoomed_fov_ = 0.0f;
        }
    }
    void set_still_speaking(sim::EntityId npc) override { still_speaking_ = npc; }

    std::optional<game::ShotPlacement> shot_point(const formats::ShotPoint& point, sim::EntityId npc,
                                                  sim::EntityId named) const override {
        sim::EntityId id = sim::kNoEntity;
        switch (point.anchor) {
        case formats::ShotAnchor::DialogTarget:
            id = npc;
            break;
        case formats::ShotAnchor::Player:
            id = simulation_->player() ? simulation_->player()->id() : sim::kNoEntity;
            break;
        case formats::ShotAnchor::World:
            return game::ShotPlacement{};
        case formats::ShotAnchor::GrappleAttacker: // A stealth kill's (docs/scripting/stealth_kills.md).
            id = stealth_kill_.active() && simulation_->player() ? simulation_->player()->id() : sim::kNoEntity;
            break;
        case formats::ShotAnchor::GrappleVictim:
            id = stealth_kill_.victim();
            break;
        case formats::ShotAnchor::Named: // The entity the caller names: the lock picked, a map camera's.
            id = named;
            break;
        default:
            return std::nullopt;
        }
        const sim::Entity* e = simulation_->entity(id);
        if (!e) {
            return std::nullopt;
        }
        game::ShotPlacement at{e->position(), e->yaw()};
        // The player's body is drawn as the renderer's kPlayerBody, facing
        // as its last command did.
        std::int32_t drawn = static_cast<std::int32_t>(id);
        if (const sim::Player* player = simulation_->player(); player && player->id() == id) {
            at.position = player->feet();
            at.yaw = player->body_yaw();
            drawn = render::CharacterRenderer::kPlayerBody;
        }
        const std::string_view pos = point.attach_pos;
        const auto lift = [&](float z) { at.position[2] += z; };
        // A map camera's point entity (its own place, an info_target) has
        // no size: its middle, top and eyes are its origin (WorldSpaceCenter,
        // EyePosition). *OpenBL's:* a brush entity's would be its bounds';
        // no shot names one so. (The lifts below stay for whoever is talked
        // to, a prop that talks too.)
        const bool character = dynamic_cast<const sim::Npc*>(e) || drawn == render::CharacterRenderer::kPlayerBody;
        if (point.anchor == formats::ShotAnchor::Named && !character &&
            (formats::iequals(pos, "EyePosition") || formats::iequals(pos, "Center") || formats::iequals(pos, "Top") ||
             formats::iequals(pos, "AbsMax"))) {
            return at;
        }
        // Characters stand on their origin, 72 units tall, eyes at 64.
        if (formats::iequals(pos, "EyePosition")) {
            if (const sim::Player* player = simulation_->player(); player && player->id() == id) {
                const auto eye = player->eye();
                at.position = {eye[0], eye[1], eye[2]};
            } else if (const auto eyes = characters_ ? characters_.peek()->eyes(drawn) : std::nullopt) {
                at.position = eyes->position; // Between its eyes as posed.
            } else {
                lift(64.0f);
            }
        } else if (formats::iequals(pos, "Center")) {
            lift(36.0f);
        } else if (formats::iequals(pos, "Top") || formats::iequals(pos, "AbsMax")) {
            lift(72.0f);
        } else if (pos.size() > 5 && formats::iequals(pos.substr(0, 5), "Bone:")) {
            std::string_view bone = pos.substr(5);
            while (!bone.empty() && bone.front() == ' ') {
                bone.remove_prefix(1);
            }
            const auto p = characters_ ? characters_.peek()->bone_position(drawn, bone) : std::nullopt;
            if (p) {
                at.position = *p;
            } else if (characters_ && characters_.peek()->posed(drawn) == false) {
                return std::nullopt; // Not drawn yet: its bones are not where they will be.
            } else {
                lift(64.0f); // No such bone drawn: about the head.
            }
        } else if (pos.size() > 11 && formats::iequals(pos.substr(0, 11), "Attachment:")) {
            std::string_view name = pos.substr(11);
            while (!name.empty() && name.front() == ' ') {
                name.remove_prefix(1);
            }
            if (const auto p = characters_ ? characters_.peek()->attachment_position(drawn, name) : std::nullopt) {
                at.position = *p;
            } else if (const auto q = simulation_->attachment_position(id, name)) {
                at.position = *q; // A prop's (a lock's camera_position), as its model rests.
            } else {
                lift(64.0f); // None drawn: about the head.
            }
        }
        return at;
    }

    // Draws from `view` when it is not the eyes (the camera keeps them).
    void view_from(viewer::Camera& camera, const game::CameraView& view) {
        player_view_ = view;
        if (const sim::Player* player = simulation_->player()) {
            player_view_feet_ = player->feet();
        }
        player_view_->fov = camera.fov;
        if (third_person_.transition() > 0.0f) {
            camera.render_from = viewer::Camera::Eye{{view.position[0], view.position[1], view.position[2]},
                                                     view.pitch, view.yaw};
        } else {
            camera.render_from.reset();
        }
    }

    // After a level change: the camera at the player's eye, walking or not.
    void follow_player(viewer::Camera& camera, bool walking) {
        walking_ = walking;
        if (const sim::Player* player = simulation_->player()) {
            const auto eye = player->eye();
            camera.position = {eye[0], eye[1], eye[2]};
        }
    }

    void set_walking(bool walking, viewer::Camera& camera) override {
        if (!walking) {
            walking_ = false;
            body_.reset();
            camera.render_from.reset();
            camera.shake = glm::vec3(0.0f);
            camera.shake_roll = 0.0f;
            camera.punch_pitch = camera.punch_yaw = 0.0f;
            punch_.reset();
            return;
        }
        sim::Player& player = simulation_->spawn_player();
        if (walking_) {
            // Walking already: the camera goes to the eyes, the player stays.
            const auto eye = player.eye();
            camera.position = {eye[0], eye[1], eye[2]};
            return;
        }
        // Down to where the camera is: feet 64 units below the eye.
        if (!player.teleport(*simulation_, {camera.position.x, camera.position.y, camera.position.z - 64.0f})) {
            std::cout << "no room to stand here; still flying\n";
            return;
        }
        walking_ = true;
        const auto eye = player.eye();
        camera.position = {eye[0], eye[1], eye[2]};
    }

    void walk(const platform::Input& input, viewer::Camera& camera, float dt) override {
        using platform::Key;
        sim::UserCommand cmd;
        cmd.forward = (command_down(input, "+forward") ? 1.0f : 0.0f) - (command_down(input, "+back") ? 1.0f : 0.0f);
        cmd.forward = std::clamp(cmd.forward + camera.mouse_forward, -1.0f, 1.0f); // Mouse look off.
        camera.mouse_forward = 0.0f; // Used once.
        cmd.side = (command_down(input, "+moveright") ? 1.0f : 0.0f) - (command_down(input, "+moveleft") ? 1.0f : 0.0f);
        // +strafe held: +right and +left step aside at cl_sidespeed instead
        // of turning (client.dll 0x10102a62; AdjustYaw returns at once,
        // 0x101025fa), and the mouse's left and right too (Camera::look).
        const bool strafe = command_down(input, "+strafe");
        if (strafe) {
            cmd.side += (command_down(input, "+right") ? 1.0f : 0.0f) - (command_down(input, "+left") ? 1.0f : 0.0f);
        }
        cmd.side = std::clamp(cmd.side + camera.mouse_side, -1.0f, 1.0f);
        camera.mouse_side = 0.0f; // Used once.
        cmd.yaw = camera.yaw;
        cmd.pitch = -camera.pitch; // Source's pitch, down positive (the camera's is up positive).
        cmd.jump = command_down(input, "+jump");
        // The buttons as Source's IN_ bits, held and newly pressed, for the
        // map's game_ui (sim::World::set_player_buttons).
        {
            std::uint32_t held = 0, pressed = 0;
            const auto button = [&](const char* command, std::uint32_t bit) {
                held |= command_down(input, command) ? bit : 0u;
                pressed |= command_pressed(input, command) ? bit : 0u;
            };
            button("+attack", sim::World::kButtonAttack);
            button("+jump", sim::World::kButtonJump);
            button("+duck", sim::World::kButtonDuck);
            button("+forward", sim::World::kButtonForward);
            button("+back", sim::World::kButtonBack);
            button("+use", sim::World::kButtonUse);
            button("+moveleft", sim::World::kButtonMoveLeft);
            button("+moveright", sim::World::kButtonMoveRight);
            button("+wpn_secondaryatk", sim::World::kButtonAttack2);
            button("+reload", sim::World::kButtonReload);
            button("+feed", sim::World::kButtonFeed);
            simulation_->set_player_buttons(held, pressed);
        }
        // The sneak key as it is held: the player's move finds its press,
        // which goes into sneak mode or out of it (docs/scripting/movement.md#sneak-mode).
        // Where the player is held below (feeding, planting, a stealth
        // kill...), the key is dropped from the command as the original
        // drops it from a frozen player's.
        cmd.crouch = command_down(input, "+duck");
        cmd.walk = command_down(input, "+speed");
        cmd.up = (command_down(input, "+moveup") ? 1.0f : 0.0f) - (command_down(input, "+movedown") ? 1.0f : 0.0f);
        // +left and +right turn the view at cl_yawspeed, 210 degrees a
        // second, times cl_anglespeedkey (0.67) while +speed is held
        // (CL_AdjustAngles, client.dll 0x101025f0 and 0x101025b0).
        if (const float turn = (command_down(input, "+left") ? 1.0f : 0.0f) - (command_down(input, "+right") ? 1.0f : 0.0f);
            turn != 0.0f && !strafe) {
            camera.yaw += turn * 210.0f * (cmd.walk ? 0.67f : 1.0f) * dt;
            cmd.yaw = camera.yaw;
        }
        sim::Player& player = simulation_->spawn_player();
        // A teleport that turns the view (point_teleport): level, along its facing.
        if (const auto yaw = player.take_view_yaw()) {
            camera.yaw = cmd.yaw = *yaw;
            camera.pitch = cmd.pitch = 0.0f;
        }
        // Frenzying, the Beast has the controls (docs/scripting/frenzy.md):
        // the keys and buttons do nothing until it passes.
        const bool beast = simulation_->frenzy().frenzying();
        // The body's model, for its look and its moves.
        bool menu_click = false, menu_wheel = false; // Used by the weapon menu this frame.
        if (player.character() && simulation_->rules()) {
            const sim::Character& c = *player.character();
            const std::tuple<int, bool, int> key{c.current("Clan"), c.male(), c.armor_index()};
            if (key != body_key_) {
                body_key_ = key;
                body_model_ = game::player_body_model(*simulation_->rules(), c, c.armor_index());
                player.set_value("model", body_model_); // What its controller NPC is made with.
                feed_animation_.preload(body_model_);
                player_female_ = !c.male();
                if (!wield(wielded_)) {
                    wield("item_w_fists");
                }
            }
            // The paces from the item in hand's walk, run and sneak
            // (docs/scripting/movement.md#speeds; vampire.dll 0x10350620
            // translates the activities before it reads the blends).
            {
                const std::string item = gun_ready_ ? readied_gun_ : fists_ ? wielded_ : std::string("item_w_unarmed");
                if (item != pace_item_) {
                    pace_item_ = item;
                    sim::PaceActivities acts;
                    acts.walk = game::player_weapon_activities(item, "ACT_WALK");
                    acts.run = game::player_weapon_activities(item, "ACT_RUN");
                    acts.sneak = game::player_weapon_activities(item, "ACT_SNEAK");
                    player.set_pace_activities(std::move(acts));
                }
            }
            // The body's shape: the beast's in the war form
            // (docs/scripting/disciplines.md#the-war-form), whose moves are
            // the shared male ones its model includes.
            if (const std::string shape = player.wolf_body() ? std::string(sim::Player::kWolfModel) : body_model_;
                shape != shape_model_) {
                shape_model_ = shape;
                if (fists_) {
                    wield(wielded_);
                }
            }
            wield_update(player);
            // The melee menu (F1, slot2): the weapons on offer, fists and
            // each melee weapon carried whose attacks the body has, the one
            // wielded highlighted. The wheel moves the highlight; the left
            // button wields the highlighted one and closes the menu; F1 again
            // closes it. (The claws are no menu's: is_visible_in_hud 0; and
            // while they are out the fists are not carried.)
            const int asked = command_pressed(input, "slot2")   ? 1
                              : command_pressed(input, "slot3") ? 2
                              : command_pressed(input, "slot5") ? 3
                                                                : 0;
            if (asked != 0 && !knockdown_ && !beast) {
                if (asked == menu_kind_) {
                    item_menu_.clear(); // Its key again: closed.
                    menu_kind_ = 0;
                } else {
                    // F1: the fists and melee weapons; F2: guns; F3: armour.
                    const auto& defs = simulation_->rules()->item_defs;
                    item_menu_.clear();
                    if (asked == 1 && c.can_wield("item_w_fists")) {
                        item_menu_.push_back("item_w_fists");
                    }
                    for (const auto& [name, count] : c.items) {
                        const auto item = defs.find(name);
                        if (count <= 0 || item == defs.end() || formats::iequals(name, "item_w_fists") ||
                            !item->second.visible_in_hud) {
                            continue;
                        }
                        const bool fits = asked == 1   ? sim::melee_item(item->second)
                                          : asked == 2 ? sim::ranged_item(item->second)
                                                       : item->second.type.starts_with("armor");
                        if (fits) {
                            item_menu_.push_back(name);
                        }
                    }
                    // In their places in the menu (bucket_position).
                    std::stable_sort(item_menu_.begin(), item_menu_.end(), [&](const std::string& a, const std::string& b) {
                        return defs.at(a).bucket_position < defs.at(b).bucket_position;
                    });
                    const std::string worn = worn_armor();
                    const std::string& current = asked == 1 ? wielded_ : asked == 2 ? readied_gun_ : worn;
                    menu_pick_ = 0;
                    for (std::size_t i = 0; i < item_menu_.size(); ++i) {
                        menu_pick_ = formats::iequals(item_menu_[i], current) ? i : menu_pick_;
                    }
                    menu_kind_ = item_menu_.empty() ? 0 : asked;
                    if (menu_kind_ != 0) {
                        // The panel opens (slot2, slot3, slot5: CHudWeaponSelection,
                        // 0x100a7ed0) with player/UI/SelectionFrame.wav, a file
                        // the shipped game lacks (a mod's would play).
                        simulation_->play_sound(player.id(), "player/ui/selectionframe.wav");
                    }
                    std::cout << (asked == 1 ? "melee" : asked == 2 ? "ranged" : "armour") << " menu: "
                              << item_menu_.size() << " items\n";
                }
            } else if (!item_menu_.empty()) {
                const bool next = command_pressed(input, "invnext"), previous = command_pressed(input, "invprev");
                menu_wheel = next || previous;
                if (menu_wheel) {
                    // invnext: the next; invprev: the one before (the wheel's
                    // down and up); the selection's sound at half volume
                    // (0x100a8040, 0x100a8420).
                    menu_pick_ = (menu_pick_ + (previous ? item_menu_.size() - 1 : 1)) % item_menu_.size();
                    simulation_->play_sound(player.id(), "player/ui/selectionframe.wav", 0.5f);
                }
                if (input.pressed(platform::MouseButton::Left)) {
                    menu_click = true;
                    hold(menu_kind_, item_menu_[menu_pick_], player);
                    item_menu_.clear();
                    menu_kind_ = 0;
                }
            }
        }
        // Frenzy (docs/scripting/frenzy.md): begun, the claws are out (the
        // clan's effect takes the fists and gives them, and nothing else may
        // be held) and the Beast takes the controls; over, they are the
        // player's again and the embrace it was in is let go.
        if (const auto change = simulation_->frenzy().take_change()) {
            if (*change) {
                std::cout << "frenzy: begins\n";
                item_menu_.clear();
                menu_kind_ = 0;
                fighter_.stop();
                gun_ready_ = false;
                // The clan's effect has taken the fists and given the claws
                // (wield_update, above, has them out); without it, the fists.
                if (const std::string hands = player.character() ? player.character()->next_best_weapon() : std::string();
                    !bare_hands(wielded_) && !wield(bare_hands(hands) ? hands : std::string("item_w_fists"))) {
                    std::cout << "frenzy: no fists to wield\n";
                }
                // The moves change under a knockdown's animations: it ends.
                knockdown_.reset();
                fists_ = true;
                camera_mode_.wield(game::CameraClass::Melee);
                if (characters_) {
                    characters_->set_player_weapon(wield_model_);
                }
                // The shadow's attacks, which the player copies: ACT_ATTACK_FRENZY
                // (frenzy_attack_01 to 03 of shared/<gender>/frenzy.mdl), with
                // the dice of what is in hand (the claws the effect gave).
                if (game::MeleeMoves frenzy = game::MeleeMoves::load(gfs_, moves_model(), "FRENZY");
                    !frenzy.of_activity("ACT_ATTACK_FRENZY").empty()) {
                    melee_moves_ = std::move(frenzy);
                }
                frenzy_target_ = sim::kNoEntity;
                frenzy_tried_ = -10;
                frenzy_unreachable_.clear();
                frenzy_heard_ = simulation_->time();
                frenzy_noise_.reset();
            } else {
                std::cout << "frenzy: ends\n";
                fighter_.stop();
                wield(wielded_); // Its own moves back.
                if (player.feeding() != sim::kNoEntity && !simulation_->frenzy().grapple()) {
                    player.stop_feeding(*simulation_);
                }
            }
        }
        // Fists (docs/scripting/melee.md): the left button readies them (a
        // melee weapon: third person) and attacks, the attack picked for the
        // movement keys held; again within an attack's combo window chains
        // its next. Z with them readied holsters them (unarmed, first person).
        // The world's clock, slowed by Celerity, and the player's, which is
        // not (docs/scripting/disciplines.md#celerity).
        player_clock_ += dt;
        // The item in hand, for the scripts' HasWeaponEquipped: the readied
        // gun, the fists or melee weapon readied, else unarmed (holstered).
        player.set_active_weapon(gun_ready_ ? readied_gun_ : fists_ ? wielded_ : std::string("item_w_unarmed"));
        // The ranged accuracy (docs/scripting/melee.md#ranged-accuracy;
        // vampire.dll 0x101600a0): another item in hand starts it at the
        // most; with a gun it drifts to what the movement and the turning
        // of the view ask, faster the better the weapon feat.
        // The view punch springs back on the player's clock (DecayPunchAngle,
        // 0x1011f720); the view and the shots' aim are the view's angles and
        // it, as is the turning the accuracy notes (0x10160222).
        punch_.update(dt);
        // Kicks the map gives the view (trigger_impact), on top.
        for (const auto& kick : simulation_->take_view_kicks()) {
            punch_.kick(kick[0], kick[1]);
        }
        // A scoped gun's zoom (docs/scripting/melee.md#zoom): the scope's
        // fov, the mouse slowed by it as client.dll slows it (the fov over
        // default_fov, times zoom_sensitivity_ratio 1, 0x100a5dc0), and the
        // sway holding the punch at least where it has wandered to.
        if (gun_ready_ && gun_zoom_block_ != std::string_view::npos) {
            const auto& items = simulation_->rules()->item_defs;
            if (const auto item = items.find(readied_gun_); item != items.end()) {
                scope_sway_.update(item->second, dt, melee_rng_);
            }
        }
        if (const int fov = zoom_fov(); fov > 0) {
            if (unzoomed_fov_ <= 0.0f) {
                unzoomed_fov_ = camera.fov;
                unzoomed_dpp_ = camera.degrees_per_pixel;
            }
            camera.fov = glm::degrees(2.0f * std::atan(std::tan(glm::radians(static_cast<float>(fov)) * 0.5f) * 0.75f));
            const float own = glm::degrees(2.0f * std::atan(std::tan(glm::radians(unzoomed_fov_) * 0.5f) * (4.0f / 3.0f)));
            camera.degrees_per_pixel = unzoomed_dpp_ * static_cast<float>(fov) / own;
            const sim::Character* c = player.character();
            const auto [sway_pitch, sway_yaw] =
                scope_sway_.offset(c ? static_cast<float>(c->trait(gun_weapon_.feat).value_or(0)) : 0.0f);
            punch_.at_least(sway_pitch, sway_yaw);
        } else {
            settle_zoom(camera);
        }
        camera.punch_pitch = -punch_.pitch(); // Source's pitch is down positive.
        // The crosshair's IFF (docs/UI.md#crosshair; the player's target
        // info, vampire.dll 0x10174580): a living character it targets is a
        // foe (2) when it hates the player (IRelationType D_HT), a friend
        // (1) when it likes them (D_LI), otherwise neither (3, grey);
        // nothing, 0. With a gun the target is the NPC a shot along the aim
        // meets within 4000 units (MASK_SHOT; the weapon's slot 0x474,
        // 0x10255430, asked when the use finders find nothing: the talkers
        // they find hide the crosshair anyway). The original also counts a
        // friend any NPC holding a handle at +0x647c (not yet identified).
        // The gun's own target, a shootable prop, beside it (sim::gun_target:
        // Interactive_Crosshair).
        target_iff_ = 0;
        gun_target_ = sim::kNoEntity;
        if (gun_ready_) {
            const formats::Vec3 eye = player.eye();
            const formats::Vec3 aim = gun_aim(player, camera); // The shot's own line.
            constexpr float kLook = 4000.0f;
            const formats::Vec3 end{eye[0] + aim[0] * kLook, eye[1] + aim[1] * kLook, eye[2] + aim[2] * kLook};
            gun_target_ = sim::gun_target(*simulation_, player.id(), eye, aim);
            const sim::Trace look =
                simulation_->trace(eye, end, {0, 0, 0}, {0, 0, 0}, sim::contents::Shot, player.id());
            const auto id = static_cast<sim::EntityId>(look.entity);
            const sim::Entity* e = look.entity >= 0 ? simulation_->entity(id) : nullptr;
            const sim::Character* who = e && sim::npc_character_class(e->classname()) ? simulation_->character(id) : nullptr;
            if (who && !sim::dead(*who)) {
                target_iff_ = npc_combat_.hates_player(*simulation_, id)                          ? 2
                              : sim::player_disposition(*e) == sim::Disposition::Like ? 1
                                                                                         : 3;
            }
        }
        camera.punch_yaw = punch_.yaw();
        // Bach's holy light (CViewEffects::ApplyShake, client.dll 0x10196990):
        // as it begins the view is turned at once to its fixed direction, an
        // offset kept while it lasts and dropped as it ends.
        if (bach_.take_holy_light_pull()) {
            camera.holy_yaw = std::remainder(game::Bach::kHolyLightYaw - (camera.yaw + camera.punch_yaw), 360.0f);
            camera.holy_pitch = std::remainder(game::Bach::kHolyLightPitch - (camera.pitch + camera.punch_pitch), 360.0f);
        }
        if (!bach_.holy_light_active()) {
            camera.holy_yaw = camera.holy_pitch = 0.0f;
        }
        if (!formats::iequals(accuracy_item_, player.active_weapon())) {
            accuracy_item_ = player.active_weapon();
            accuracy_.reset(camera.pitch + camera.punch_pitch, camera.yaw + camera.punch_yaw);
        }
        if (gun_ready_) {
            const sim::Character* c = player.character();
            const formats::Vec3& v = player.velocity();
            const bool moving = command_down(input, "+forward") || command_down(input, "+back") ||
                                command_down(input, "+moveleft") || command_down(input, "+moveright") ||
                                command_down(input, "+jump");
            accuracy_.update(gun_sizes_, c ? static_cast<float>(c->trait(gun_weapon_.feat).value_or(0)) : 0.0f,
                             std::hypot(v[0], v[1], v[2]), moving, camera.pitch + camera.punch_pitch,
                             camera.yaw + camera.punch_yaw, dt);
        }
        // Reloading (docs/scripting/melee.md#reloading): R, or by itself
        // with the magazine empty and the fire buttons up (ItemPostFrame,
        // 0x10254125); a reload is let go if the gun is put away.
        if (!gun_ready_) {
            reloading_ = false;
        }
        if (gun_ready_) {
            const bool firing = command_down(input, "+attack") || command_down(input, "+wpn_secondaryatk");
            if (reloading_ && gun_singly_ && firing && magazine(readied_gun_) > 0) {
                reload_stop_ = true; // The shells in end it after this one (0x10239680).
            }
            check_reload(player);
            const sim::Character* c = player.character();
            if (command_pressed(input, "+reload") && !reloading_ && fight_clock_ >= draw_until_) {
                start_reload(player);
            } else if (gun_auto_reload_ && !reloading_ && !firing && magazine(readied_gun_) <= 0 && c &&
                       c->ammo.contains(readied_gun_) && c->ammo.at(readied_gun_) > 0 && fight_clock_ >= next_shot_) {
                start_reload(player);
            } else if (gun_auto_switch_ && !reloading_ && !firing && !command_down(input, "+reload") && c &&
                       magazine(readied_gun_) <= 0 && (!c->ammo.contains(readied_gun_) || c->ammo.at(readied_gun_) <= 0) &&
                       fight_clock_ > next_shot_) {
                // Out of ammunition altogether: the next best weapon
                // (docs/scripting/melee.md#out-of-ammunition; ItemPostFrame's
                // ReloadOrSwitchWeapons, vampire.dll 0x102540d4).
                switch_from_empty(player);
            }
        }
        // The gun in first person: at the eyes, facing the view.
        if (gun_ready_ && !gun_view_model_.empty() && !camera_mode_.third_person() && zoom_fov() == 0) {
            render::ViewModel vm;
            vm.model = gun_view_model_;
            vm.alpha = obfuscate_look_.alpha();
            vm.eye = player.eye();
            // Its idle drift along the world's axes (docs/CAMERA.md#the-bob).
            const formats::Vec3 idle = game::view_model_idle(settings_.time);
            for (int i = 0; i < 3; ++i) {
                vm.eye[i] += idle[i];
            }
            // Turned with the punch, as the view (CalcViewModelView takes the
            // punched angles, client.dll 0x1019145d).
            vm.yaw = camera.yaw + camera.punch_yaw;
            vm.pitch = -(camera.pitch + camera.punch_pitch);
            vm.activity = vm_activity_;
            vm.restart = vm_restart_;
            vm.started = vm_started_;
            vm.idle = gun_act(magazine(readied_gun_) > 0 ? "ACT_VM_IDLE" : "ACT_VM_IDLE_EMPTY");
            const sim::Character* c = player.character();
            vm.hands = view_hands(c);
            vm.hands_activity = hands_activity(vm.hands, vm.activity);
            vm.hands_idle = hands_activity(vm.hands, vm.idle);
            // The game's fovs are horizontal at 4:3: default_fov 75, viewmodel_fov 54.
            // (The camera's fov is vertical: tan(h / 2) = tan(v / 2) * 4 / 3.)
            vm.lateral_scale = std::tan(glm::radians(camera.fov) * 0.5f) * (4.0f / 3.0f) / std::tan(glm::radians(27.0f));
            vm.rate = c ? sim::celerity_rate(*c) : 1.0f;
            view_model_ = vm;
        } else {
            view_model_.reset();
        }
        view_model_at_view_ = false;
        // Picking a lock (docs/scripting/locks.md): the lockpick in hand
        // (CBasePlayer switches to the lock's item, 0x10167e00), whose
        // camera_class is force_1st: first person until it is put away, then
        // the view as it was, as the item held before comes back
        // (SwitchToLastWeapon, 0x10167fd0). Its view model plays
        // ACT_VM_PRIMARYATTACK over and over (CWeaponLockpick's 0x103f4f40,
        // from the lock's think each time it is ready), drawn where the lock's
        // camera is (the Intrusion shot draws it, DrawViewmodel 1); the attack
        // does nothing meanwhile (0x10253f20).
        if (simulation_->lockpicking() != sim::kNoEntity) {
            if (!lockpick_view_held_) {
                lockpick_view_held_ = true;
                lockpick_in_third_person_ = camera_mode_.third_person();
            }
            camera_mode_.set_third_person(false);
            player.set_active_weapon("item_g_lockpick");
            const auto& items = simulation_->rules()->item_defs;
            if (const auto item = items.find("item_g_lockpick"); item != items.end() && !item->second.view_model.empty()) {
                render::ViewModel vm;
                vm.model = item->second.view_model;
                vm.alpha = obfuscate_look_.alpha();
                vm.activity = vm.idle = "ACT_VM_PRIMARYATTACK";
                const sim::Character* c = player.character();
                vm.hands = view_hands(c);
                vm.lateral_scale = std::tan(glm::radians(camera.fov) * 0.5f) * (4.0f / 3.0f) / std::tan(glm::radians(27.0f));
                vm.rate = c ? sim::celerity_rate(*c) : 1.0f;
                view_model_ = vm;
                view_model_at_view_ = true;
            }
        } else if (lockpick_view_held_) {
            lockpick_view_held_ = false;
            camera_mode_.set_third_person(lockpick_in_third_person_);
        }
        // A stealth kill (docs/scripting/stealth_kills.md): sneaking up
        // behind an NPC that has not noticed the player, with a melee
        // weapon, the attack (or the use key) kills it in one move; the HUD
        // shows the offer meanwhile.
        const bool may_stealth = !stealth_kill_.active() && !fighter_.current() && !knockdown_ && !beast &&
                                 player.feeding() == sim::kNoEntity && !feed_animation_.active();
        const auto busy = [&](sim::EntityId id) {
            return npc_combat_.fighting(id) || talking(id);
        };
        const sim::StealthKillTarget stealth =
            may_stealth ? sim::find_stealth_victim(*simulation_, player, -camera.pitch, camera.yaw, !gun_ready_, busy)
                        : sim::StealthKillTarget{};
        stealth_target_ = stealth.refusal == sim::StealthKillRefusal::None ? stealth.victim : sim::kNoEntity;
        const auto try_stealth_kill = [&]() {
            if (stealth_target_ == sim::kNoEntity) {
                return false;
            }
            const auto& items = simulation_->rules()->item_defs;
            const auto item = items.find(wielded_);
            std::string prefix = item != items.end() ? item->second.anim_prefix : std::string("fists");
            for (char& ch : prefix) {
                ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
            }
            if (!stealth_kill_.start(*simulation_, npc_actions_, player, body_model_, stealth_target_, prefix,
                                     fight_clock_)) {
                if (stealth_kill_.refused()) {
                    std::cout << "stealth kill: refused (a burning croucher)\n";
                } else {
                    std::cout << "stealth kill: no " << prefix << " animations\n";
                }
                return false;
            }
            std::cout << "stealth kill: " << simulation_->entity(stealth_target_)->targetname() << " ("
                      << stealth_kill_.attacker_sequence() << ")\n";
            npc_combat_.interrupt(stealth_target_);
            simulation_->criminal_act(1, -1, "Grapple"); // StartGrappleAttack's.
            sim::play_item_sound(*simulation_, wielded_, "stealth_kill_success", player.id());
            // A stealth kill is an attack that keeps Obfuscate 3's cover.
            simulation_->perception().note_player_action(sim::kObfuscateAttacking);
            simulation_->perception().note_stealth_kill();
            if (!stealth_view_held_) {
                stealth_in_third_person_ = camera_mode_.third_person();
            }
            stealth_view_held_ = true;
            camera_mode_.set_third_person(true);
            stealth_target_ = sim::kNoEntity;
            // The original's cinematic (event 4050 "Stealth_Kill"): one of
            // stealth_kill.txt's four shots, run between the events.
            stealth_shot_ = "Stealth_Kill_" + std::to_string(1 + static_cast<int>(melee_rng_() % 4));
            return true;
        };
        // Dead, the Beast drives nothing: Event_Killed removes the frenzy's
        // shadow, the controller NPC (vampire.dll 0x10163c16).
        if (beast && !knockdown_ && !player.dead()) {
            frenzy_drive(player, camera, cmd, dt);
        }
        // (In the embrace a click lets the victim go, below, and does nothing else.)
        const bool click = !beast && command_pressed(input, "+attack") && !knockdown_ && !menu_click &&
                           simulation_->lockpicking() == sim::kNoEntity && simulation_->planting() == sim::kNoEntity &&
                           simulation_->dancing() == sim::kNoEntity && player.feeding() == sim::kNoEntity &&
                           !feed_animation_.active();
        // An allow_autofire gun's attack held fires again as it comes due.
        const bool held_attack = !beast && command_down(input, "+attack") && !knockdown_ && !menu_click &&
                                 simulation_->lockpicking() == sim::kNoEntity &&
                                 simulation_->planting() == sim::kNoEntity && simulation_->dancing() == sim::kNoEntity &&
                                 player.feeding() == sim::kNoEntity && !feed_animation_.active();
        const bool autofire = gun_ready_ && gun_autofire_ && held_attack && !click;
        // A Toggle_Primary_Mode gun's secondary attack (each a press).
        if (gun_ready_ && !beast && !knockdown_ && command_pressed(input, "+wpn_secondaryatk")) {
            if (gun_toggle_ != std::string_view::npos) {
                toggle_fire_mode(player);
            } else if (gun_zoom_block_ != std::string_view::npos) {
                cycle_zoom(player); // A scoped gun's zoom (docs/scripting/melee.md#zoom).
            }
        }
        if (click && simulation_->physics().carried()) {
            // The physics hand: attack throws what it holds (docs/scripting/physics.md#the-physics-hand).
            simulation_->physics().throw_carried(*simulation_);
        } else if (gun_ready_ && (click || (autofire && !simulation_->physics().carried()))) {
            // Along the view and its punch (0x10176520), or at the crosshair in third person.
            fire(player, gun_aim(player, camera), click);
        } else if (click && try_stealth_kill()) {
            // Killed instead of swinging (CWeaponMelee's attack, 0x103eaca0).
        } else if (click) {
            if (!fists_) {
                fists_ = true;
                camera_mode_.wield(game::CameraClass::Melee);
                if (characters_) {
                    characters_->set_player_weapon(wield_model_);
                }
            }
            std::uint32_t held = 0;
            held |= command_down(input, "+forward") ? game::buttons::Forward : 0;
            held |= command_down(input, "+back") ? game::buttons::Back : 0;
            held |= command_down(input, "+moveleft") ? game::buttons::MoveLeft : 0;
            held |= command_down(input, "+moveright") ? game::buttons::MoveRight : 0;
            held |= command_down(input, "+jump") ? game::buttons::Jump : 0;
            fighter_.press(melee_moves_, held, !player.on_ground(), player_clock_);
            last_attack_ = fight_clock_; // Readied for 5 s (0x1015fdf0).
            simulation_->perception().note_player_action(sim::kObfuscateAttacking);
        }
        // Committed to an attack, the controls do nothing until it is over
        // (as in the original): the attack's own motion carries the player,
        // no faster than the fastest pace (docs/scripting/melee.md#the-lunge:
        // W1's lunge and the claws' leap are held to it, the jabs step in whole).
        // Each attack faces where the view looks as it starts
        // (cl_meleefaceattack 1) and keeps that facing while the camera
        // turns freely around the player.
        if (knockdown_) {
            // Thrown: in the air until it lands, the controls waiting.
            cmd.forward = 0;
            cmd.side = 0;
            cmd.jump = false;
            cmd.yaw = knockdown_->yaw;
        } else if (fighter_.current()) {
            if (fighter_.count() != faced_attack_) {
                faced_attack_ = fighter_.count();
                attack_yaw_ = camera.yaw;
                std::cout << "attack: " << fighter_.current()->label << "\n";
            }
            cmd.forward = 0;
            cmd.side = 0;
            cmd.jump = false;
            cmd.yaw = attack_yaw_;
            // Its root motion over this frame, as a velocity (the player's
            // move keeps it within the fastest pace, as the original's does).
            if (dt > 0) {
                const auto step = fighter_.root_motion(player_clock_ - dt, player_clock_, attack_yaw_);
                cmd.driven = std::array<float, 2>{step[0] / dt, step[1] / dt};
                // (A frenzy's blows are the shadow's, an NPC's: its motion whole.)
                if (!beast) {
                    cmd.driven_up = step[2] / dt;
                }
            }
        }
        // Feeding (+feed, F; docs/scripting/feeding.md#the-feed-key): while F
        // is down and the player is in no embrace, a feed is tried on whoever
        // is in front (IN_FEED held, 0x101728f0); once fed, it goes on by
        // itself until F, attack, jump or a movement key is pressed again, a
        // second after it began at the earliest (0x10169960), or the victim
        // is dry. A feed refused is not tried again before F is pressed anew
        // (OpenBL's: the original's refused grab plays out instead). While
        // the embrace lasts the player stands still, seen from behind.
        if (!command_down(input, "+feed")) {
            feed_refused_ = false;
        }
        // The seductive embrace a script began (pc.SeductiveFeed, a
        // conversation's last reply; docs/scripting/feeding.md#seduction):
        // once the conversation is over, the embrace and its camera.
        if (player.feeding_seductively() && !feed_animation_.active() && !session_.dialogue()) {
            const sim::EntityId victim = player.feeding();
            if (feed_animation_.start(*simulation_, npc_actions_, player, body_model_, victim, fight_clock_, true)) {
                npc_combat_.interrupt(victim);
                begin_feed_view(player, camera.yaw, true);
                std::cout << "feed: seduces " << victim << " at " << fight_clock_ << " s\n";
            } else {
                player.stop_feeding(*simulation_); // No embrace in the models.
            }
        }
        if (!beast && command_down(input, "+feed") && !feed_refused_ && player.feeding() == sim::kNoEntity &&
            !feed_animation_.active() && !fighter_.current() && !knockdown_) {
            const sim::EntityId victim = sim::find_feed_victim(*simulation_, player, -camera.pitch, camera.yaw);
            if (victim != sim::kNoEntity && !begin_feed(player, victim, camera.yaw)) {
                feed_refused_ = true;
            }
        }
        if (simulation_->frenzy().grapple() && player.feeding() == sim::kNoEntity) {
            simulation_->frenzy().grapple_over(); // (FeedInterrupt clears its flags.)
        }
        // (OpenBL's: never a rat's. The original asks the same of one, but
        // its one point of blood is drunk 0.6 s in, before the keys count.)
        if (player.feeding() != sim::kNoEntity && !beast && !simulation_->frenzy().grapple() &&
            !player.feeding_rat() && fight_clock_ - feed_started_ >= 1.0f &&
            (command_pressed(input, "+feed") || command_pressed(input, "+attack") || command_pressed(input, "+jump") ||
             command_pressed(input, "+forward") || command_pressed(input, "+back") ||
             command_pressed(input, "+moveleft") || command_pressed(input, "+moveright"))) {
            std::cout << "feed: let go after " << fight_clock_ - feed_started_ << " s\n";
            player.stop_feeding(*simulation_);
        }
        // OpenBL's lasting blood: a feed of a second or more over, blood about the mouth.
        if (const sim::EntityId feeding = player.feeding(); feeding != fed_on_) {
            if (fed_on_ != sim::kNoEntity && fight_clock_ - feed_started_ >= 1.0f) {
                blood_on(player.id(), fed_on_, BloodOn::Mouth, false);
            }
            fed_on_ = feeding;
        }
        // Held by a zombie (docs/scripting/zombies.md#the-grab): each new
        // press of attack, jump, a movement key or feed shortens the hold.
        // (The hold itself moves on with the NPCs, each frame: update_npcs.)
        if (player.grabbed_by() != sim::kNoEntity) {
            grab_pressed_ = grab_pressed_ || command_pressed(input, "+feed") || command_pressed(input, "+attack") ||
                            command_pressed(input, "vdiscipline_last") || command_pressed(input, "+jump") ||
                            command_pressed(input, "+forward") || command_pressed(input, "+back") ||
                            command_pressed(input, "+moveleft") || command_pressed(input, "+moveright");
        }
        if (payphone_.active()) {
            cmd.forward = 0; // On the phone, and hanging up.
            cmd.side = 0;
            cmd.jump = false;
            cmd.crouch = false;
            // The view turns with the player to the phone, so the third
            // person's camera is behind it (OpenBL's: the original's turn
            // of the view in the grapple was not read).
            camera.yaw = cmd.yaw = payphone_.yaw();
        }
        if (player.feeding() != sim::kNoEntity || feed_animation_.active()) {
            cmd.forward = 0;
            cmd.side = 0;
            cmd.jump = false;
            cmd.crouch = false;
            if (feed_animation_.active()) {
                cmd.yaw = feed_animation_.yaw();
            }
        }
        // Vomiting a feed's blood (docs/scripting/feeding.md#after-the-feed):
        // the player stands still, seen from behind while it lasts (OpenBL's:
        // the original's camera then was not read).
        if (player.vomiting()) {
            cmd.forward = 0;
            cmd.side = 0;
            cmd.jump = false;
            cmd.crouch = false;
            if (!vomit_view_held_) {
                vomit_in_third_person_ = camera_mode_.third_person();
                vomit_view_held_ = true;
                camera_mode_.set_third_person(true);
            }
        } else if (vomit_view_held_ && player.feeding() == sim::kNoEntity && !feed_animation_.active()) {
            vomit_view_held_ = false;
            camera_mode_.set_third_person(vomit_in_third_person_);
        }
        // The Holster input (docs/scripting/melee.md#zoom): the empty hands.
        if (player.take_holster_request()) {
            put_away();
        }
        // The physics hand (player_pickup's Init, 0x1040cfd0): taking hold
        // of something holsters the weapon in hand, and letting go deploys
        // it again (its Shutdown, 0x1040d0a0). The weapon stays the one in
        // hand: what was held last is left as it was.
        if (const bool carrying = static_cast<bool>(simulation_->physics().carried()); carrying && !carry_put_away_) {
            const auto last = last_held_;
            carry_put_away_ = in_hand();
            put_away();
            last_held_ = last;
        } else if (!carrying && carry_put_away_) {
            const auto [kind, item] = *std::exchange(carry_put_away_, std::nullopt);
            if (kind != 0) {
                hold(kind, item, player);
            }
        }
        // Planting astrolite at a bomb site (docs/scripting/triggers.md#bomb-sites):
        // the player is held (vampire.dll's +0x1d60 bit 1) while its body
        // plays ACT_PLACE_BOMB. (OpenBL's: seen from behind while it lasts,
        // as vomiting; the original's site asks for no view.) Dancing on a
        // dance floor (docs/scripting/triggers.md#dance-floors) holds the
        // player likewise while its body plays ACT_DANCE. (OpenBL's: seen
        // from behind too; no view change was found for it.)
        if (simulation_->planting() != sim::kNoEntity || simulation_->dancing() != sim::kNoEntity) {
            cmd.forward = 0;
            cmd.side = 0;
            cmd.jump = false;
            cmd.crouch = false;
            if (!plant_view_held_) {
                plant_in_third_person_ = camera_mode_.third_person();
                plant_view_held_ = true;
                camera_mode_.set_third_person(true);
            }
        } else if (plant_view_held_) {
            plant_view_held_ = false;
            camera_mode_.set_third_person(plant_in_third_person_);
        }
        if (simulation_->dancing() == sim::kNoEntity) {
            dance_floor_shown_ = sim::kNoEntity; // The next dance picks again.
        }
        // Obfuscate's cover reads the keys (vampire.dll 0x10146e5e): use held
        // is using, feed held an attack; so is being at a computer (the
        // player's use entity). A stealth kill under way is neither feeding
        // nor an attack on someone.
        if (command_down(input, "+use") || at_computer_) {
            simulation_->perception().note_player_action(sim::kObfuscateUsing);
        }
        if (command_down(input, "+feed")) {
            simulation_->perception().note_player_action(sim::kObfuscateAttacking);
        }
        // An attack's activity is an attack for as long as it plays, not the
        // press alone (0x10146e20 reads the activity SetAnimation picked).
        if (fighter_.current()) {
            simulation_->perception().note_player_action(sim::kObfuscateAttacking);
        }
        if (stealth_kill_.active()) {
            simulation_->perception().note_stealth_kill();
        }
        // A stealth kill: the player stands over the victim, facing it.
        if (stealth_kill_.active()) {
            cmd.forward = 0;
            cmd.side = 0;
            cmd.jump = false;
            cmd.crouch = false;
            cmd.yaw = stealth_kill_.yaw();
        }
        if (!retired_moves_.empty() && !fighter_.current() && !knockdown_) {
            retired_moves_.clear();
        }
        // An early press waits only while the player could still swing.
        if (!fists_ || gun_ready_ || knockdown_ || player.dead() || stealth_kill_.active() ||
            player.feeding() != sim::kNoEntity || feed_animation_.active()) {
            fighter_.forget_press();
        }
        // TAB (+wpn_secondaryatk) with a melee weapon readied: the guard,
        // which blocks or dodges blows it faces (docs/scripting/melee.md).
        guarding_ = fists_ && !beast && command_down(input, "+wpn_secondaryatk") && !fighter_.current() && !knockdown_;
        // A swing beginning warns the NPCs it is aimed at
        // (MeleeRollAndSendNotice): their rolls are made now, and one that
        // will dodge or block starts to.
        if (const game::MeleeAttack* a = fighter_.current(); a && !a->hits.empty() && fighter_.count() != noticed_) {
            noticed_ = fighter_.count();
            if (!sim::play_item_sound(*simulation_, wielded_, "attack", player.id())) {
                sim::play_item_sound(*simulation_, wielded_, "swish", player.id());
            }
            warn_npcs(player);
        }
        player.move(*simulation_, cmd, dt);
        if (player.on_ladder() != was_on_ladder_) {
            was_on_ladder_ = player.on_ladder();
            std::cout << "ladder: " << (was_on_ladder_ ? "on" : "off") << " at " << player.feet()[0] << " "
                      << player.feet()[1] << " " << player.feet()[2] << "\n";
            // Climbing is done with empty hands: the weapon in hand is put
            // away getting on, and taken back getting off, however (the
            // original keeps it in m_hLastLadderItem and switches to
            // item_w_unarmed, vampire.dll 0x101236fc; back at 0x10183330,
            // from the leap off and from leaving the ladder, 0x101276ba).
            // The view stays as it was (a melee weapon's third person too),
            // and togglecamera switches it on the ladder as with empty
            // hands anywhere. OpenBL's: in the original the switch to
            // item_w_unarmed ends a melee weapon's third person (the
            // footage climbs in first person).
            if (was_on_ladder_) {
                const bool third = camera_mode_.third_person();
                ladder_item_ = in_hand();
                put_away();
                camera_mode_.set_third_person(third);
            } else if (ladder_item_.first != 0 && !beast) {
                hold(ladder_item_.first, ladder_item_.second, player);
                ladder_item_ = {0, {}};
            }
        }
        // Thrown and down: the landing (and getting up) plays as a reaction.
        if (knockdown_ && fight_clock_ - knockdown_->started > 0.1f && player.on_ground()) {
            fighter_.recoil(*knockdown_->land, player_clock_);
            faced_attack_ = fighter_.count();
            attack_yaw_ = knockdown_->yaw;
            knockdown_.reset();
        }
        const auto eye = player.eye();
        camera.position = {eye[0], eye[1], eye[2]};
        // The walking bob (docs/CAMERA.md#the-bob; CalcView adds it to the
        // view's height alone, client.dll 0x101912da): the eyes the shots
        // leave from, and the gun in the hand, stay where they are.
        {
            const formats::Vec3& v = player.velocity();
            camera.position.z +=
                view_bob_.update(dt, std::hypot(v[0], v[1]), !camera_mode_.third_person(), player.on_ground());
        }
        // The view: at the eyes, or the third-person camera behind them.
        // togglecamera (Z; client.dll 0x100ff800) flips it: with a gun
        // (camera class ranged) the choice is kept in camera_prefs; unarmed
        // (noswitch) it simply flips. A melee weapon's third person is a flag
        // of its own (+0xf8, set by its class, 0x1009c27c), and with it set
        // and an item of type Weapon_Melee in hand (the item types' first,
        // id 0: weapon info +0x24d0) togglecamera holsters it (inven_holster)
        // and goes back to first person. Every melee item the player wields
        // here is a Weapon_Melee; the claws (type hidden) would stay out, in
        // third person.
        // holster (H): the weapon in hand put away, the hands taken
        // (client.dll's holster sends inven_holster: vampire.dll 0x100d5f10
        // switches to item_w_unarmed); dropitem (Backspace) drops the
        // weapon in hand (inven_drop_curr, 0x100d5e30: Weapon_Drop);
        // lastinv (\) takes back the weapon held before.
        if (!beast && command_pressed(input, "holster")) {
            holster_command(false); // client.dll 0x101023d0 sends inven_holster.
        }
        if (!beast && command_pressed(input, "dropitem")) {
            const std::string item = gun_ready_ ? readied_gun_ : fists_ ? wielded_ : std::string();
            if (!item.empty()) {
                inventory_action(ui::Inventory::Request::Drop, item);
            }
        }
        if (!beast && command_pressed(input, "lastinv")) {
            select_last_item(player);
        }
        if (command_pressed(input, "togglecamera") && !beast) {
            if (gun_ready_) {
                // A gun with scope ranges lets its zoom go
                // (force_sniper_third_person: client.dll 0x100ff86c,
                // vampire.dll 0x100d60c0, the range back to the first
                // unzoomed one, 0x1023a2a0).
                if (!gun_scopes_.empty()) {
                    drop_zoom();
                }
                camera_mode_.toggle(game::CameraClass::Ranged);
            } else if (fists_) {
                fists_ = false;
                camera_mode_.set_third_person(false);
                if (characters_) {
                    characters_->set_player_weapon({}); // Holstered.
                }
            } else {
                camera_mode_.toggle(game::CameraClass::NoSwitch);
            }
        }
        // The swing (docs/scripting/melee.md#what-a-swing-strikes): its
        // points' rays through the NPCs' hulls, its box over the physics
        // props and what breaks; each struck once a stretch of a record.
        bool bounced = false;
        for (const game::MeleeStrike& strike : fighter_.update(melee_moves_, player_clock_, player.feet(), player.facing())) {
            for (std::size_t i = 0; i < simulation_->entity_count(); ++i) {
                const sim::Entity* e = simulation_->entity(static_cast<sim::EntityId>(i));
                const sim::Character* sheet = e ? simulation_->character(e->id()) : nullptr;
                if (!e || e->hidden() || e->removed() || !sim::npc_character_class(e->classname()) ||
                    (sheet && sim::dead(*sheet)) || fighter_.struck(strike, e->id())) {
                    continue;
                }
                // Its collision box: the NPC's hull where it stands.
                const formats::Vec3 o = e->position();
                const formats::Vec3 lo{o[0] + sim::kNpcHullMins[0], o[1] + sim::kNpcHullMins[1], o[2] + sim::kNpcHullMins[2]};
                const formats::Vec3 hi{o[0] + sim::kNpcHullMaxs[0], o[1] + sim::kNpcHullMaxs[1], o[2] + sim::kNpcHullMaxs[2]};
                if (const auto at = game::strike_meets_box(strike, lo, hi)) {
                    fighter_.mark_struck(strike, e->id());
                    resolve_blow(player, e->id(), strike, *at);
                }
            }
            // The physics props whose box the strike's box meets (MeleeSwingStep
            // gathers what is in it, UTIL_EntitiesInBox). A blow at what is
            // not a character skips the dice: its points are the weapon's
            // dice (docs/scripting/physics.md#damage).
            for (std::size_t i = 0; i < simulation_->entity_count(); ++i) {
                const auto id = static_cast<sim::EntityId>(i);
                const sim::Entity* e = simulation_->entity(id);
                const sim::PhysicsProps::Body* b = simulation_->physics().body(id);
                if (!e || !b || e->hidden() || e->removed() || fighter_.struck(strike, id)) {
                    continue;
                }
                formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
                for (std::size_t c = 0; c < b->points.size(); ++c) {
                    const formats::Vec3 v = sim::PhysicsProps::corner(*b, c);
                    for (std::size_t k = 0; k < 3; ++k) {
                        lo[k] = std::min(lo[k], v[k]);
                        hi[k] = std::max(hi[k], v[k]);
                    }
                }
                if (game::strike_overlaps(strike, lo, hi)) {
                    fighter_.mark_struck(strike, id, true);
                    blow_on_prop(player, id, lo, hi);
                }
            }
            // And the rest that breaks (a container with health: the swing's
            // mask, 0x22102080, holds the breakables' flag 0x20000000), by
            // the box about its shape (docs/scripting/containers.md#breaking-them).
            for (std::size_t i = 0; i < simulation_->entity_count(); ++i) {
                const auto id = static_cast<sim::EntityId>(i);
                const sim::Entity* e = simulation_->entity(id);
                if (!e || e->hidden() || e->removed() || !e->breakable() || simulation_->physics().body(id) ||
                    fighter_.struck(strike, id)) {
                    continue;
                }
                if (const auto box = simulation_->prop_box(id); box && game::strike_overlaps(strike, box->first, box->second)) {
                    fighter_.mark_struck(strike, id, true);
                    blow_on_prop(player, id, box->first, box->second);
                }
            }
            // A wall met head on bounces the swing (0x10343fa8, the
            // player's): a point's ray meeting the world (solid, window,
            // grate, moveable) on a face that stands (|normal z| < 0.3), the
            // player facing it within 45 degrees, within 20 units of their
            // feet across the ground: the attack's blocked reaction, as when
            // an NPC blocks it.
            if (!bounced && fighter_.current()) {
                constexpr std::int32_t kWorld =
                    sim::contents::Solid | sim::contents::Window | sim::contents::Grate | sim::contents::Moveable;
                const float y = player.facing() / 57.29578f;
                const formats::Vec3 feet = player.feet();
                for (const auto& [from, to] : strike.rays) {
                    const sim::Trace tr = simulation_->trace(from, to, {0, 0, 0}, {0, 0, 0}, kWorld, player.id());
                    if (tr.fraction >= 1.0f || tr.start_solid || std::abs(tr.normal[2]) >= 0.3f) {
                        continue;
                    }
                    const float nh = std::hypot(tr.normal[0], tr.normal[1]);
                    const bool facing = nh > 0.0f && -(std::cos(y) * tr.normal[0] + std::sin(y) * tr.normal[1]) / nh >= 0.7071f;
                    if (facing && std::hypot(tr.end[0] - feet[0], tr.end[1] - feet[1]) <= 20.0f) {
                        if (const game::MeleeAttack* r = melee_moves_.recoil(fighter_.current()->blocked)) {
                            std::cout << "swing bounces off the wall\n";
                            fighter_.recoil(*r, player_clock_);
                            bounced = true;
                        }
                        break;
                    }
                    // Not bounced: the wall's impact, once a swing (the flag
                    // at +0xaa0), norm; no decal (docs/scripting/damage.md#impact-effects).
                    if (wall_impact_attack_ != fighter_.count()) {
                        wall_impact_attack_ = fighter_.count();
                        show_impact(surface_hit(tr), wielded_, sim::ImpactOutcome::Norm);
                        crack_glass_by_blow(tr, true); // OpenBL's.
                    }
                }
            }
            if (bounced) {
                break;
            }
        }
        // Console commands the scripts ran (`ccmd`), for the game to take.
        take_script_console();
        // Celerity in force: a supernatural act of its level less one, half a
        // second at a time (0x1017e760).
        if (const sim::Character* c = player.character(); c && c->current("Active_Celerity") > 1) {
            simulation_->supernatural_act(c->current("Active_Celerity") - 1, 0.5, "Celerity");
        }
        const sim::EntityId self = player.id();
        // The camera's spring lets go while the screen fades (the think's
        // snap, 0x100fd4dd: from a tenth of a second before the player's
        // fade begins to its end, or its hold), so what a fade hides (a
        // teleport, a scene's cut) is not seen sprung across.
        if (simulation_->screen_fade() > 0.0f) {
            third_person_.snap();
        }
        // In a conversation or a camera track's shot (whose cinematic bars
        // stand for the original's), the body is drawn whole or not at all.
        const bool whole_fade = session_.dialogue() != nullptr || simulation_->camera_override().has_value();
        third_person_.set_whole_fade(whole_fade);
        const game::CameraView view = third_person_.update(
            eye, camera.pitch, camera.yaw, camera_mode_.third_person(), dt,
            [&](const formats::Vec3& from, const formats::Vec3& to, float r) {
                constexpr std::int32_t mask =
                    sim::contents::Solid | sim::contents::Window | sim::contents::Grate | sim::contents::Moveable;
                const sim::Trace t = simulation_->trace(from, to, {-r, -r, -r}, {r, r, r}, mask, self);
                return game::CameraHit{t.start_solid ? 0.0f : t.fraction, t.normal};
            });
        view_from(camera, view);
        third_person_arm_ = {view.position[0] - eye[0], view.position[1] - eye[1], view.position[2] - eye[2]};
        // The feeding camera, circling up and away from the eyes, eased in
        // from the view and back to it over half a second.
        // (A zombie's grab is seen in the plain third-person view: the
        // feeding camera is for the player's own feeds.)
        feed_blend_ = std::clamp(
            feed_blend_ + (feed_animation_.active() && !feed_animation_.zombie() ? 2.0f : -2.0f) * dt, 0.0f, 1.0f);
        if (feed_blend_ > 0.0f) {
            const float since = fight_clock_ - feed_started_;
            const game::CameraView fv =
                game::blend_views(feed_eye_, view,
                                  seduced_ ? game::seduction_view(feed_eye_, feed_yaw_, since)
                                           : game::feeding_view(feed_eye_, feed_yaw_, since),
                                  feed_blend_);
            camera.render_from = viewer::Camera::Eye{{fv.position[0], fv.position[1], fv.position[2]}, fv.pitch, fv.yaw};
        } else if (feed_view_held_) {
            feed_view_held_ = false;
            camera_mode_.set_third_person(fed_in_third_person_); // The view as it was.
        }
        // A stealth kill over: the view as it was (it is seen from behind
        // meanwhile; the original's cinematic shot is not yet played).
        if (stealth_view_held_ && !stealth_kill_.active()) {
            stealth_view_held_ = false;
            camera_mode_.set_third_person(stealth_in_third_person_);
        }
        // The war form: seen in third person from the start of the change
        // into it to the end of the change back (the player's m_bWolf has
        // the same say as a melee weapon in hand, vampire.dll 0x1015ff40).
        if (player.wolf()) {
            if (!wolf_view_held_) {
                wolf_view_held_ = true;
                wolf_in_third_person_ = camera_mode_.third_person();
            }
            if (!camera_mode_.third_person()) {
                camera_mode_.set_third_person(true);
            }
        } else if (wolf_view_held_) {
            wolf_view_held_ = false;
            camera_mode_.set_third_person(wolf_in_third_person_);
        }
        // Dead (docs/scripting/damage.md#death): the body falls limp
        // (ACT_DIERAGDOLL: a ragdoll), seen in third person by the death
        // camera, the feeding camera's circling drawn back faster, eased in
        // as the feeding camera is.
        if (player.dead()) {
            if (!died_at_) {
                // Killed, the weapon is holstered and the fov reset
                // (vampire.dll 0x10163af0, 0x10163db5): the zoom goes, and
                // a blow under way (a frenzy's too) lands on no one.
                drop_zoom();
                fighter_.stop();
                settle_zoom(camera);
                died_at_ = fight_clock_;
                death_eye_ = eye;
                death_yaw_ = camera.yaw;
                camera_mode_.set_third_person(true);
                const formats::Vec3 v = player.velocity();
                dying_[player.id()] = {v[0], v[1], v[2]};
            }
            death_blend_ = std::min(death_blend_ + 2.0f * dt, 1.0f);
            const game::CameraView dv = game::blend_views(
                death_eye_, view, game::death_view(death_eye_, death_yaw_, fight_clock_ - *died_at_), death_blend_);
            camera.render_from = viewer::Camera::Eye{{dv.position[0], dv.position[1], dv.position[2]}, dv.pitch, dv.yaw};
        } else if (died_at_) {
            // Alive again (a game loaded): the body stands, the view as ever.
            died_at_.reset();
            death_blend_ = 0;
            ragdolls_.erase(player.id());
            dying_.erase(player.id());
            std::erase_if(burnings_waiting_, [&](const auto& b) { return b.first.body == player.id(); });
            if (characters_) {
                characters_->set_ragdoll(render::CharacterRenderer::kPlayerBody, {});
            }
        }
        // The body, while the view is not wholly at the eyes: an attack under
        // way, else how it moves.
        game::BodyAnimation animation = body_animator_.update(
            player.velocity(), player.body_yaw(), player.on_ground(), player.jumping(), player.crouched(),
            player.settings.walk_speed, player.wish_speed(), dt, player.water_level(), player.on_ladder() ? 1 : 0);
        // The weapon's stance (docs/CAMERA.md#weapon-stances): SetAnimation's
        // activity, ACT_AIM standing and the plain walk and run while the
        // weapon is readied (5 s after an attack: 0x1015ff40), else ACT_IDLE
        // and the relaxed walk and run; through the weapon's table and the
        // player's, the first the body has. Standing with none of its own,
        // the idles as ever.
        {
            const std::string item = gun_ready_ ? readied_gun_ : fists_ ? wielded_ : std::string("item_w_unarmed");
            // (The war form never stands readied: SetAnimation leaves a
            // wolf its plain stance, vampire.dll 0x10164b06.)
            const bool readied = item != "item_w_unarmed" && !player.wolf() &&
                                 fight_clock_ - last_attack_ < game::kWeaponReadySeconds;
            std::string base;
            if (animation.sequence == "idle01") {
                base = readied ? "ACT_AIM" : "ACT_IDLE";
            } else if (animation.sequence == "walk") {
                base = readied ? "ACT_WALK" : "ACT_WALK_RELAXED";
            } else if (animation.sequence == "run") {
                base = readied ? "ACT_RUN" : "ACT_RUN_RELAXED";
            } else if (animation.sequence == "sneak") {
                base = "ACT_SNEAK";
            } else if (animation.sequence == "crouch") {
                base = "ACT_CROUCH";
            }
            if (!base.empty() && !moves_model().empty()) {
                if (body_activities_model_ != moves_model()) {
                    body_activities_ = game::model_activities(gfs_, moves_model());
                    body_activities_model_ = moves_model();
                }
                const std::string chosen =
                    game::first_present(game::player_weapon_activities(item, base), body_activities_);
                if (!chosen.empty() && !formats::iequals(chosen, "ACT_IDLE") && !formats::iequals(chosen, "ACT_AIM") &&
                    !formats::iequals(chosen, "ACT_WALK") && !formats::iequals(chosen, "ACT_RUN") &&
                    !formats::iequals(chosen, "ACT_SNEAK") && !formats::iequals(chosen, "ACT_CROUCH")) {
                    animation.sequence = chosen; // Else the plain one, as the animator names it.
                }
                if (const std::string shown = chosen.empty() ? base : chosen; shown != stance_shown_) {
                    stance_shown_ = shown;
                    std::cout << "stance: " << item << " " << base << " -> " << shown << '\n';
                }
            }
        }
        // Feeding: the body plays the embrace; a victim drained falls limp.
        const auto fed = feed_animation_.update(
            *simulation_, npc_actions_, feed_animation_.zombie() ? player.held() : player.feeding() != sim::kNoEntity,
            fight_clock_);
        if (!feed_animation_.active() && player.grabbed_by() != sim::kNoEntity) {
            player.end_zombie_grab(); // The release has played out.
            std::cout << "zombie: you are free\n";
        }
        if (grab_view_held_ && player.grabbed_by() == sim::kNoEntity) {
            grab_view_held_ = false;
            camera_mode_.set_third_person(grabbed_in_third_person_);
        }
        if (const sim::EntityId drained = feed_animation_.take_drained(); drained != sim::kNoEntity) {
            if (characters_) {
                characters_->set_weapon(static_cast<std::int32_t>(drained), {}); // Dropped.
            }
            dying_[drained] = {0.0f, 0.0f, 0.0f}; // Limp where it was held.
        }
        // A stealth kill: the body plays its move; the victim dies as it ends
        // and falls from where its own sequence left it.
        const auto stealth_body = stealth_kill_.update(*simulation_, fight_clock_);
        if (const sim::EntityId slain = stealth_kill_.take_killed(); slain != sim::kNoEntity) {
            // Killed outright, as CBasePlayer 0x10165d90 kills (Event_Killed,
            // never TakeDamage): OnDeath without OnDamaged, no pain, no floater.
            simulation_->kill_npc(slain, player.id());
            if (characters_) {
                characters_->set_weapon(static_cast<std::int32_t>(slain), {}); // Dropped.
            }
            dying_[slain] = {0.0f, 0.0f, 0.0f};
            std::cout << "stealth kill: " << simulation_->entity(slain)->targetname() << " dead\n";
        }
        if (stealth_body) {
            animation.sequence = stealth_body->sequence;
            animation.restart = stealth_body->restart;
            animation.move_yaw = 0;
            animation.speed = 0;
        } else if (call_body_) {
            animation.sequence = call_body_->sequence;
            animation.restart = call_body_->restart;
            animation.move_yaw = 0;
            animation.speed = 0;
        } else if (fed) {
            animation.sequence = fed->sequence;
            animation.restart = fed->restart;
            animation.move_yaw = 0;
            animation.speed = 0;
        } else if (simulation_->planting() != sim::kNoEntity) {
            // The site's activity (0x102111f0, read by SetAnimation's state
            // 0xa, 0x10164e69): place_bomb, looping.
            animation.sequence = "ACT_PLACE_BOMB";
            animation.move_yaw = 0;
            animation.speed = 0;
        } else if (simulation_->dancing() != sim::kNoEntity) {
            // The floor's activity (0x10231480): ACT_DANCE, one of its three
            // (dance01 to 03) picked by weight as the dance begins, looping.
            if (dance_floor_shown_ != simulation_->dancing() || dance_model_ != moves_model()) {
                dance_floor_shown_ = simulation_->dancing();
                dance_model_ = moves_model();
                dance_sequence_ = game::weighted_sequence(gfs_, moves_model(), "ACT_DANCE", dance_seed_);
                std::cout << "dance: " << (dance_sequence_.empty() ? "no ACT_DANCE" : dance_sequence_) << '\n';
            }
            animation.sequence = dance_sequence_.empty() ? "ACT_DANCE" : dance_sequence_;
            animation.move_yaw = 0;
            animation.speed = 0;
        } else if (const auto& vomit = player.vomiting()) {
            using Phase = sim::Player::Vomit::Phase;
            animation.sequence = vomit->phase == Phase::Into   ? "vomit_into"
                                 : vomit->phase == Phase::Idle ? "vomit_idle"
                                                               : "vomit_getout";
            animation.restart = vomit->loops;
            animation.move_yaw = 0;
            animation.speed = 0;
        } else if (knockdown_) {
            // Thrown: its first moves, then the flight's loop.
            const bool into = fight_clock_ - knockdown_->started < knockdown_->into->duration;
            animation.sequence = (into ? knockdown_->into : knockdown_->idle)->label;
            animation.restart = knockdown_->number;
        } else if (const game::MeleeAttack* a = fighter_.current()) {
            animation.sequence = a->label;
            animation.restart = fighter_.count();
        } else if (const game::MeleeAttack* guard = guarding_ ? melee_moves_.reaction("ACT_PREBLOCK") : nullptr) {
            animation.sequence = guard->label; // The guard, held.
        } else if (simulation_->frenzy().frenzying() && animation.sequence == "run") {
            // The shadow's run, copied (ACT_RUN_FRENZY; the first of its three).
            animation.sequence = "frenzy_aggressive_run";
            animation.move_yaw = 0.0f;
        }
        // A scene (docs/scripting/camera_tracks.md): a controller NPC stands
        // in for the player, or a camera track has the view. The body is
        // seen whatever the view, where the controller is, playing what it
        // plays (draw() places and fades it each frame).
        const sim::EntityId puppet = simulation_->player_controller();
        staged_ = puppet != sim::kNoEntity || simulation_->camera_override().has_value() || shot_body_ == true;
        if (const game::NpcActions::Playing* p = puppet != sim::kNoEntity ? npc_actions_.playing(puppet) : nullptr) {
            animation.sequence = p->activity.empty() ? p->sequence : p->activity;
            animation.restart = p->number;
            animation.move_yaw = 0;
            animation.speed = npc_actions_.ground_speed(*simulation_, puppet, animation.sequence);
        }
        // A move that takes the whole body (a stealth kill, the embrace, a
        // knockdown, a scene's, the war form's change...) ends the gun's layer
        // (a reload's or a shot's), and one that has run out is gone. *OpenBL's*: of the
        // original's special states' animators, one is read clearing the
        // player's layer (0x10165330); the others are not read.
        if (body_layer_ && (fight_clock_ >= body_layer_->start + body_layer_->seconds || stealth_body || call_body_ ||
                            fed || simulation_->planting() != sim::kNoEntity ||
                            simulation_->dancing() != sim::kNoEntity || player.vomiting() || knockdown_ ||
                            puppet != sim::kNoEntity || player.wolf_morph_start() >= 0 || died_at_)) {
            body_layer_.reset();
        }
        body_.reset();
        // Unseen in first person, the body still moves while disciplines
        // show particles on it (their glow at its bones).
        const bool glowing = player.character() && !sim::discipline_particles(*player.character()).empty();
        // Obfuscate: the body seen through, its highlight over it while
        // the cover holds (docs/scripting/disciplines.md#obfuscate).
        const float seen = obfuscate_look_.alpha();
        body_cover_ = 0.0f;
        // In first person, posed unseen for its shadow (OpenBL's: the
        // original casts none there; docs/RENDERING.md#character-shadows),
        // with shadows on and the player not flying through walls.
        const bool shadow_body = !third_person_.body_visible() && !staged_ && options_ && options_->shadows > 0 &&
                                 !player.noclip();
        if (shot_body_ != false && (third_person_.body_visible() || glowing || staged_ || shadow_body) &&
            !body_model_.empty()) {
            body_cover_ = third_person_.body_visible() ? third_person_.body_alpha() * obfuscate_look_.hidden() : 0.0f;
            const float celerity = player.character() ? sim::celerity_rate(*player.character()) : 1.0f;
            body_ = render::PlayerBody{moves_model(),
                                       player.feet(),
                                       player.body_yaw(),
                                       third_person_.body_visible() ? third_person_.body_alpha() * seen : 0.0f,
                                       animation.sequence,
                                       animation.move_yaw,
                                       animation.speed * celerity, // Per second of the world's, which it is drawn on.
                                       animation.restart,
                                       celerity * animation.rate,
                                       // Source's pitch, held within -180..180 (0x10164a71).
                                       -camera.pitch};
            body_->shadow_only = shadow_body;
            // A cinematic's animation models while it has the controller
            // (sp_ninesintro's entire_scene is in them, not the body's model).
            if (const game::ChoreoScenes::Extra* extra = puppet != sim::kNoEntity ? choreo_.extra(puppet) : nullptr) {
                body_->extra_models = extra->models;
                body_->rename_from = extra->from;
                body_->rename_to = extra->to;
            }
            // The war form's change: a double of what the body changes into
            // over it, both playing ACT_WOLF_MORPH (0x101f8935, 0x101f8a2c),
            // for kWolfMorph seconds.
            if (const double start = player.wolf_morph_start(); start >= 0) {
                body_->morph_model = player.wolf_morph_to_beast() ? std::string(sim::Player::kWolfModel) : body_model_;
                body_->morph = static_cast<float>((simulation_->time() - start) / sim::Player::kWolfMorph);
                body_->sequence = "ACT_WOLF_MORPH";
                body_->restart = static_cast<std::uint32_t>(start * 1000.0);
                body_->move_yaw = 0.0f;
                body_->speed = 0.0f;
                body_->rate = 1.0f;
            }
            // The gun's layer over it (a reload's or a shot's), from its
            // start (seen from the first person's view or not).
            if (body_layer_) {
                body_->layer = body_layer_->name;
                body_->layer_start = body_layer_->start;
                body_->layer_seconds = body_layer_->seconds;
            }
        }
        // A screen shake (a Potence killing blow's) moves the view.
        const game::ShakeOffset shake = shake_.update(fight_clock_, dt);
        camera.shake = {shake.offset[0], shake.offset[1], shake.offset[2]};
        camera.shake_roll = shake.roll;
        // The ship's waves (env_floating_camera) raise and roll it too.
        if (const auto& waves = simulation_->floating_camera()) {
            const game::ShakeOffset w =
                game::floating_camera(waves->amplitude, waves->frequency, waves->duration, waves->yaw,
                                      static_cast<float>(simulation_->time() - waves->start), camera.yaw);
            camera.shake.z += w.offset[2];
            camera.shake_roll += w.roll;
        }
        // Disciplines, as the original: the mouse wheel selects the next or
        // previous power or discipline, the right button uses it (MOUSE2,
        // vdiscipline_last), F8 ends them all (vdiscipline_endall). The left
        // button is for attacking.
        if (sim::Character* c = player.character()) {
            const bool next = command_pressed(input, "invnext"), previous = command_pressed(input, "invprev");
            if ((next || previous) && !menu_wheel) {
                // Down: the next; up: the previous. No panel opens: with none
                // open, client.dll's invnext and invprev (0x100aa720) only
                // send VLastDiscipline_Next or _Prev; the selected one shows
                // in the blood ring.
                // Each power of a discipline whose powers are chosen
                // (Dominate's Trance, BrainWipe, ...) before the next
                // discipline (docs/UI.md#the-hud).
                sim::select_next_discipline(*c, previous);
                const auto picked = c->shown_discipline();
                std::cout << "discipline: " << (picked ? picked->discipline + " (" + picked->name + ")" : "none") << "\n";
            }
            if (command_pressed(input, "vdiscipline_last") && !beast) {
                const auto shown = c->shown_discipline();
                const sim::Activation a = sim::activate_selected_discipline(*c, simulation_->allow_renewables());
                // Raised, not renewed: a renewal changes no level and runs no action.
                if (a == sim::Activation::Activated && shown) {
                    discipline_act(shown->discipline, c->current("Active_" + shown->discipline));
                }
                if (a == sim::Activation::Conditions) {
                    simulation_->infobar("Need_More_Blood"); // 0x100d8d61.
                }
                if (a == sim::Activation::Targeted && shown) {
                    cast_targeted(player, camera, shown->discipline, shown->level);
                } else {
                    const std::string_view said = !sim::activation_message(a).empty() ? sim::activation_message(a)
                                                  : a == sim::Activation::TurnedOff  ? std::string_view("off")
                                                  : a == sim::Activation::Renewed    ? std::string_view("renewed")
                                                                                     : std::string_view("on");
                    std::cout << (shown ? shown->discipline : std::string("no discipline")) << ": " << said << "\n";
                }
            }
            // A power aimed at others shown: whom it is aimed at, for its
            // highlight (docs/scripting/disciplines.md#powers-aimed-at-others).
            const auto shown_now = c->shown_discipline();
            aim_power_ = shown_now ? targeted_power(shown_now->discipline, shown_now->level) : nullptr;
            aim_target_ = aim_power_ && !formats::iequals(aim_power_->affects, "Self")
                              ? sim::find_discipline_target(*simulation_, player, -camera.pitch, camera.yaw,
                                                            aim_power_->range)
                              : sim::kNoEntity;
            // Auspex's focus (game::InsightFocus;
            // docs/scripting/disciplines.md#auspex-focus): *OpenBL's* target
            // for the original's insight drawing, the character under the
            // crosshair within the aura's reach, while Auspex's aura shows.
            {
                const sim::AuraSight sight = sim::aura_sight(*c);
                std::optional<std::uint32_t> focus;
                if (sight.kind == sim::AuraSight::Kind::Aura) {
                    const sim::EntityId seen =
                        sim::find_discipline_target(*simulation_, player, -camera.pitch, camera.yaw, sight.radius);
                    if (seen != sim::kNoEntity) {
                        focus = seen;
                    }
                }
                if (focus && focus != insight_.target()) {
                    if (const sim::Entity* seen = simulation_->entity(*focus)) {
                        std::cout << "auspex: looks at " << seen->targetname() << " (" << seen->classname() << ")\n";
                    }
                }
                insight_.update(focus, game::insight_intensity(c->current("Active_Auspex")), dt);
            }
            if (command_pressed(input, "vdiscipline_endall")) {
                sim::end_all_disciplines(*c);
            }
        }
        if (command_pressed(input, "+use") && stealth_target_ != sim::kNoEntity && !stealth_kill_.active() && !menu_click) {
            // The use key tries the stealth kill first (CBasePlayer::PlayerUse).
            try_stealth_kill();
        } else if (command_pressed(input, "+use")) {
            const glm::vec3 f = camera.forward();
            const sim::EntityId target = simulation_->use_target(player.id(), eye, {f.x, f.y, f.z});
            const sim::Character* sheet = simulation_->character(target);
            // (Planting or picking a lock, use goes to that: World::use.)
            if (const sim::Entity* npc = simulation_->entity(target);
                npc && npc->talks() && !(sheet && sim::dead(*sheet)) && simulation_->planting() == sim::kNoEntity &&
                simulation_->lockpicking() == sim::kNoEntity && simulation_->dancing() == sim::kNoEntity) {
                // Its notice (the troika NPC's vt+0x49c, 0x102c21c0, which
                // PlayerUse asks, 0x10167a87): refused (hidden from it by
                // Obfuscate, fighting, fleeing, afraid ...), nothing is used.
                if (const std::string_view why = simulation_->talk_refusal(target); !why.empty()) {
                    if (why == "does not notice the player") {
                        std::cout << npc->targetname() << " does not notice the player\n";
                    } else {
                        std::cout << npc->targetname() << " will not talk now (" << why << ")\n";
                    }
                    return;
                }
                if (session_.start_dialogue(target)) {
                    std::cout << "talking to " << npc->targetname() << "\n";
                } else {
                    std::cout << npc->targetname() << " has nothing to say\n";
                }
                return;
            }
            const sim::EntityId used = simulation_->use(player.id(), eye, {f.x, f.y, f.z});
            if (const sim::Entity* e = simulation_->entity(used)) {
                std::cout << "used " << (e->targetname().empty() ? e->classname() : e->targetname() + " (" + e->classname() + ")")
                          << "\n";
            }
        }
    }

    // Player start, or the middle of the world bounds.
    void place_camera(viewer::Camera& camera) const {
        for (const auto& e : bsp_.entities) {
            auto cls = e.find("classname");
            if (cls == e.end() || cls->second != "info_player_start") {
                continue;
            }
            if (auto o = e.find("origin"); o != e.end()) {
                std::istringstream(o->second) >> camera.position.x >> camera.position.y >> camera.position.z;
                camera.position.z += 64.0f; // eye height
            }
            if (auto a = e.find("angles"); a != e.end()) {
                std::istringstream(a->second) >> camera.pitch >> camera.yaw;
                camera.pitch = -camera.pitch; // Source's pitch is down positive.
            }
            return;
        }
        const auto& world = bsp_.models.at(0);
        for (int k = 0; k < 3; ++k) {
            camera.position[k] = (world.mins[k] + world.maxs[k]) * 0.5f;
        }
    }

    // The frame in three parts (Scene::advance, update, record): one after
    // another here; the game's loop runs record() on the render thread.
    void draw(rhi::CommandList& cmd, const glm::mat4& projection, const glm::mat4& view, const viewer::Camera& camera,
              float scene_time) override {
        advance(scene_time);
        update(projection, view, camera, scene_time);
        record(cmd);
    }
    bool records_apart() const override { return true; }
    bool record_first() const override { return panel_.has_value(); }

    void advance(float scene_time) override {
        // Celerity slows the world as much as it quickens the player
        // (docs/scripting/disciplines.md#celerity): everything but the
        // player runs on the world's clock.
        const float time = world_time(scene_time);
        frame_time_ = time;
        Profile::Lap lap;
        // The server runs on the scene clock (it stops while paused).
        if (simulation_clock_ && time > *simulation_clock_ && !map_changed_) {
            // How lit the player is, for how well NPCs see it sneak
            // (docs/scripting/perception.md#stealth; vampire.dll 0x103517e0):
            // the engine's light at one of three points of its box a frame,
            // in turn (an eighth from the top, an eighth from the bottom, the
            // middle; sim::light_at), their sum over 12 (0.083325), within
            // worldlight_min and _max (0, 1).
            if (simulation_->player()) {
                const sim::Player& p = *simulation_->player();
                const float height = p.maxs()[2];
                static constexpr std::array<float, 3> kAt = {0.875f, 0.125f, 0.5f};
                const formats::Vec3 point{p.feet()[0], p.feet()[1], p.feet()[2] + kAt[stealth_sample_] * height};
                stealth_samples_[stealth_sample_] = sim::light_at(*simulation_, point, frame_styles_);
                stealth_sample_ = (stealth_sample_ + 1) % kAt.size();
                const float light = (stealth_samples_[0] + stealth_samples_[1] + stealth_samples_[2]) * 0.083325f;
                simulation_->perception().set_player_light(std::clamp(light, 0.0f, 1.0f));
            }
            map_changed_ = session_.advance(time - *simulation_clock_);
            take_script_console(); // What the step's statements ran, before the frame is drawn.
        }
        simulation_clock_ = time;
        lap("draw: session advance");
        if (!map_changed_) {
            for (const sim::EntityId id : simulation_->take_model_changes()) {
                apply_model(id);
            }
            update_conversation(time);
            update_npcs(time);
        }
        lap("draw: npcs");
    }

    void update(const glm::mat4& projection, const glm::mat4& view, const viewer::Camera& camera,
                float scene_time) override {
        const float time = frame_time_;
        Profile::Lap lap;
        for (const auto& [id, controllers] : pending_faces_) {
            if (characters_) {
                characters_->set_face(static_cast<std::int32_t>(id), controllers);
            }
        }
        pending_faces_.clear();
        // The options' part in the renderers (set_options).
        if (options_) {
            settings_.bumpmaps = bump_option_ && options_->bump_mapping;
            if (characters_) {
                characters_->set_shadow_mode(
                    static_cast<render::CharacterRenderer::ShadowMode>(std::clamp(options_->shadows, 0, 3)));
            }
            if (options_->combat_effects != drawn_combat_effects_ && world_) {
                world_->set_combat_decals(options_->combat_effects);
            }
            drawn_combat_effects_ = options_->combat_effects;
        }
        record_.bloom = options_ && options_->bloom;
        record_.occlusion = options_ && options_->ambient_occlusion;
        record_.shafts = options_ && options_->light_shafts;
        record_.enhanced_water = options_ && options_->enhanced_water;
        record_.enhanced_rain = options_ && options_->enhanced_rain;
        record_.tone_mapping = options_ && options_->tone_mapping;
        record_.wet_reflections = options_ && options_->wet_reflections;
        record_.puddles = options_ && options_->puddles;
        record_.lamp_shadows = options_ && options_->lamp_shadows;
        record_.skin = options_ && options_->skin_shading;
        record_.wet_characters = options_ && options_->wet_characters;
        record_.floor_reflections = options_ && options_->floor_reflections;
        record_.dust = options_ && options_->dust_in_light;
        record_.smooth_lighting = options_ && options_->smooth_lighting;
        record_.soft_particles = options_ && options_->soft_particles;
        record_.glass = options_ && options_->realistic_glass;
        record_.glass_hits = glass_hits_;
        // Bach's holy light: while it blinds the player, the cone of rays
        // moves on by the world's clock (stopping with it), once per drawn
        // frame (CGodLight::Update; docs/scripting/bach.md#on-the-players-screen).
        if (bach_.holy_light_active()) {
            god_rays_.update(holy_clock_ >= 0.0f ? std::clamp(time - holy_clock_, 0.0f, 0.1f) : 0.0f);
            holy_clock_ = time;
            record_.holy_light = god_rays_.rays();
        } else {
            holy_clock_ = -1.0f;
            record_.holy_light.reset();
        }
        // What the player can use glows (docs/UI.md#use-icons): the
        // material's Sine proxy on $alpha, as its vmt has it.
        if (props_) {
            const sim::Player* p = simulation_->player();
            const glm::vec3 f = camera.forward();
            // (Nothing while a lock is picked: the player's use is the lock's;
            // footage of the original shows its knob unlit then.)
            const sim::EntityId target =
                p && !at_computer_ && simulation_->lockpicking() == sim::kNoEntity
                    ? simulation_->use_target(p->id(), {camera.position.x, camera.position.y, camera.position.z},
                                              {f.x, f.y, f.z})
                    : sim::kNoEntity;
            // (A door aimed at answers with its knob on the player's side:
            // that knob glows, as the original's icon search has it.)
            const auto icon = p ? simulation_->use_icon(target) : std::nullopt;
            const sim::EntityId glowing = target;
            // The highlights' Sine proxies on $alpha, as their vmts have them.
            struct Glow {
                const char* material;
                float lo, hi, period;
                bool additive;
            };
            static constexpr Glow kGlows[] = {
                {"highlights/default", 0.0f, 0.15f, 0.5f, true},
                {"highlights/weapon", 0.25f, 1.0f, 0.25f, true},
                {"hud/LockHighlight_OPEN", 0.15f, 0.45f, 1.5f, false},
                {"hud/LockHighlight_LOCKED", 0.70f, 0.75f, 1.5f, false},
            };
            const Glow* glow = nullptr;
            for (const Glow& g : kGlows) {
                if (icon && icon->highlight == g.material) {
                    glow = &g;
                }
            }
            if (glow && glowing != sim::kNoEntity) {
                const float wave = 0.5f + 0.5f * std::sin(scene_time * 6.2831853f / glow->period);
                props_->set_highlight(static_cast<std::int32_t>(glowing), glow->material,
                                      glow->lo + (glow->hi - glow->lo) * wave, glow->additive);
            } else {
                props_->set_highlight(-1, {}, 0.0f, true);
            }
        }
        lap("draw: use glow");
        // Physics bodies drawn between their ticks move on every frame,
        // whether or not anything else changed; and once more as they stop,
        // to be drawn where they lie.
        const bool between = simulation_->physics().drawn_between();
        if (simulation_->revision() != simulation_revision_ || between || drew_between_) {
            simulation_revision_ = simulation_->revision();
            drew_between_ = between;
            // Items lying about (the map's, and weapons the dead drop): their
            // world models, once each.
            for (; props_ && items_drawn_ < simulation_->entity_count(); ++items_drawn_) {
                const sim::Entity* e = simulation_->entity(static_cast<sim::EntityId>(items_drawn_));
                if (e && e->id() == simulation_->player_controller()) {
                    continue; // Never drawn: the player's body is, in its place.
                }
                if (e && characters_ && items_drawn_ >= bsp_.entities.size() && sim::npc_character_class(e->classname())) {
                    // Made while the map runs (an npc_maker's): drawn, armed.
                    formats::BspEntity keys;
                    for (const auto& [key, value] : e->keyvalues()) {
                        keys[key] = value;
                    }
                    characters_->add_character(static_cast<std::int32_t>(items_drawn_), keys);
                    std::cout << "spawned " << e->classname() << " " << e->targetname() << " at " << e->position()[0] << " " << e->position()[1] << " " << e->position()[2] << "\n";
                    arm_npc(static_cast<sim::EntityId>(items_drawn_));
                    continue;
                }
                // Items dropped, the gibs of broken props, env_shooter's, and panes of glass falling out whole.
                if (!e || !(e->classname().starts_with("item_") || e->classname() == "prop_physics" ||
                            e->classname() == "gib" || e->classname() == "prop_base" ||
                            e->classname() == "window_pane") ||
                    !e->drawn()) {
                    continue;
                }
                std::string model(e->value("model"));
                if (model.empty() && simulation_->rules()) {
                    const auto def = simulation_->rules()->item_defs.find(e->classname());
                    model = def != simulation_->rules()->item_defs.end() ? def->second.world_model : "";
                }
                if (model.empty() || formats::normalize_game_path(model).ends_with("w_null.mdl")) {
                    continue;
                }
                formats::Vec3 angles{};
                std::sscanf(std::string(e->value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
                props_->add_entity_model(static_cast<std::int32_t>(items_drawn_), model, e->position(), angles);
                if (items_drawn_ >= bsp_.entities.size() && e->classname().starts_with("item_")) {
                    std::cout << "laid " << e->classname() << " at " << e->position()[0] << " " << e->position()[1]
                              << " " << e->position()[2] << "\n";
                }
            }
            std::vector<render::EntityState> states(simulation_->entity_count());
            std::map<sim::EntityId, sim::EntityId> changing;
            animated_props_.clear();
            std::map<sim::EntityId, std::string> worn;
            for (std::size_t i = 0; i < states.size(); ++i) {
                const sim::Entity* e = simulation_->entity(static_cast<sim::EntityId>(i));
                states[i].hidden = e->hidden() || e->removed() || zombies_.buried(e->id()) ||
                                   // A pane falling out whole: its pieces fall instead (OpenBL's).
                                   (options_ && options_->realistic_glass && e->classname() == "window_pane");
                states[i].skin = e->skin();
                states[i].body = e->body();
                states[i].alpha = e->alpha(simulation_->time());
                if (const auto* npc = dynamic_cast<const sim::Npc*>(e); npc && npc->corpse_fade_start() >= 0) {
                    states[i].frozen = true; // CorpseFade's StopAnimation.
                }
                // A boss changing shape: it and its double, until the change is over.
                if (const auto* boss = sim::npc_character_class(e->classname()) ? dynamic_cast<const sim::Npc*>(e) : nullptr;
                    boss && !e->removed() && boss->transform_start() >= 0 && !boss->transform_double()) {
                    changing[e->id()] = boss->transform_partner();
                }
                if (e->animation() && !e->removed()) {
                    animated_props_.push_back(static_cast<sim::EntityId>(i));
                }
                // An ornament someone wears, shown: merged onto them.
                if (const sim::EntityId owner = e->worn_by(); owner != sim::kNoEntity && !states[i].hidden) {
                    worn[owner] = formats::normalize_game_path(e->value("model"));
                }
                // What it plays: a sequence the game's systems started, else
                // its body's stance, else its own idle. A change of either
                // starts the new one.
                std::uint64_t key = 0;
                if (const game::NpcActions::Playing* p = npc_actions_.playing(static_cast<sim::EntityId>(i))) {
                    states[i].sequence = p->activity.empty() ? p->sequence : p->activity;
                    states[i].sequence_hold = p->hold;
                    states[i].move_yaw = p->move_yaw;
                    states[i].poses = p->poses;
                    states[i].flexes = p->flexes;
                    states[i].sequence_rate = p->rate;
                    key = (std::uint64_t{1} << 32) | p->number;
                } else if (const auto shown = bodies_.shown(static_cast<sim::EntityId>(i))) {
                    states[i].sequence = shown->label;
                    states[i].sequence_cycle = shown->start_cycle;
                    key = (std::uint64_t{2} << 32) | shown->number;
                } else if (sim::tzimisce_runner_class(e->classname()) && e->value("small_hull") == "1") {
                    states[i].sequence = "ACT_TZ_IDLE2"; // A runner small in a pipe idles crawling.
                }
                // Ming Xiao's regrowth gestures (her overlay layers).
                if (formats::iequals(e->classname(), "npc_VMingXiao") && !e->removed()) {
                    if (const auto* npc = dynamic_cast<const sim::Npc*>(e); npc && npc->ming_xiao()) {
                        const sim::MingXiaoState& m = *npc->ming_xiao();
                        for (int t = 0; t < sim::kMingTentacles; ++t) {
                            const double start = m.regrow_gestures[static_cast<std::size_t>(t)];
                            if (start != sim::MingXiaoState::kNever) {
                                states[i].layers.push_back({std::string(sim::ming_xiao_regrow_activity(t)), start,
                                                            static_cast<float>(simulation_->time() - start)});
                            }
                        }
                    }
                }
                // The gestures a power's end played over its victim
                // (DisciplineVictims::gestures: Blood Strike's flinch).
                for (const game::DisciplineVictims::Gesture& g : discipline_victims_.gestures()) {
                    if (g.id == static_cast<sim::EntityId>(i)) {
                        states[i].layers.push_back({g.activity, g.start, static_cast<float>(simulation_->time() - g.start)});
                    }
                }
                if (auto it = sequence_stamps_.find(i); it == sequence_stamps_.end()) {
                    if (key != 0) {
                        states[i].sequence_number = sequence_stamps_.emplace(i, std::pair(key, ++sequence_stamp_)).first->second.second;
                    }
                } else {
                    if (it->second.first != key) {
                        it->second = {key, ++sequence_stamp_};
                    }
                    states[i].sequence_number = it->second.second;
                }
                if (const game::ChoreoScenes::Extra* extra = choreo_.extra(static_cast<sim::EntityId>(i))) {
                    states[i].extra_models = extra->models; // A choreographed scene's.
                    states[i].rename_from = extra->from;
                    states[i].rename_to = extra->to;
                }
                if (const auto t = simulation_->drawn_transform(static_cast<sim::EntityId>(i))) {
                    states[i].transform = std::array<float, 12>{
                        t->rotation[0], t->rotation[1], t->rotation[2], t->translation[0],
                        t->rotation[3], t->rotation[4], t->rotation[5], t->translation[1],
                        t->rotation[6], t->rotation[7], t->rotation[8], t->translation[2]};
                }
            }
            if (characters_ && worn != worn_ornaments_) {
                for (const auto& [owner, model] : worn_ornaments_) {
                    if (!worn.contains(owner)) {
                        characters_->set_ornament(static_cast<std::int32_t>(owner), {});
                    }
                }
                for (const auto& [owner, model] : worn) {
                    if (const auto had = worn_ornaments_.find(owner); had == worn_ornaments_.end() || had->second != model) {
                        characters_->set_ornament(static_cast<std::int32_t>(owner), model);
                    }
                }
                worn_ornaments_ = std::move(worn);
            }
            // A change of shape over: the boss drawn as ever again, and
            // standing idle in its new shape (SET_AS_MONSTER, then ACT_IDLE).
            for (const auto& [boss, twin] : shape_changes_) {
                if (!changing.contains(boss)) {
                    if (characters_) {
                        characters_->set_shape_change(static_cast<std::int32_t>(boss), static_cast<std::int32_t>(twin),
                                                      std::nullopt);
                    }
                    npc_actions_.stop(*simulation_, boss);
                }
            }
            // One starting: Andrei holds his ACT_ANDREI_TRANSFORM pose through
            // it (SCHED_VSABBATLEADER_TRANSFORM_TO_BEAST's activity).
            for (const auto& [boss, twin] : changing) {
                const sim::Entity* e = simulation_->entity(boss);
                if (!shape_changes_.contains(boss) && e && e->classname() == "npc_VSabbatLeader") {
                    npc_actions_.play(*simulation_, boss, {"ACT_ANDREI_TRANSFORM"}, time, 1.0f, false);
                }
            }
            shape_changes_ = std::move(changing);
            world_->set_entity_states(states);
            sprites_->set_entity_states(states);
            if (props_) {
                props_->set_entity_states(states);
            }
            if (characters_) {
                characters_->set_entity_states(states);
                draw_copy_props(time);
                draw_flight_models();
            }
            // Area portals open and close with their doors.
            if (visibility_ && area_portals_) {
                for (const auto& [portal, open] : simulation_->portals()) {
                    visibility_->set_portal_open(static_cast<std::uint16_t>(portal), open);
                    main_visibility_->set_portal_open(static_cast<std::uint16_t>(portal), open);
                    for (const auto& m : monitor_visibility_) {
                        m->set_portal_open(static_cast<std::uint16_t>(portal), open);
                    }
                }
            }
        }
        // Props playing their sequences (sim::Entity::animation): a switch
        // thrown, a gate banged open, the palms swaying.
        if (props_) {
            for (const sim::EntityId id : animated_props_) {
                const sim::Entity* e = simulation_->entity(id);
                if (!e || !e->animation()) {
                    continue;
                }
                const sim::Entity::Animation& a = *e->animation();
                // Held: where it had got to then.
                const double at = a.held >= 0 ? std::min(simulation_->time(), a.held) : simulation_->time();
                const auto elapsed = static_cast<float>(at - a.started);
                std::string_view sequence = a.sequence;
                float cycle = 1.0f;
                if (a.seconds > 0 && a.loops) {
                    cycle = std::fmod(std::max(elapsed, 0.0f) / a.seconds, 1.0f);
                } else if (a.seconds > 0 && elapsed < a.seconds) {
                    cycle = std::max(elapsed, 0.0f) / a.seconds;
                } else if (!a.then.empty()) {
                    sequence = a.then;
                    cycle = 0.0f;
                }
                props_->set_entity_pose(static_cast<std::int32_t>(id), std::string(sequence), cycle);
            }
        }
        lap("draw: entity states");
        settings_.time = time;
        // The world's wetness (sim::World::wetness) drives GlobalWetness.
        materials_->update({.time = time, .wetness = simulation_ ? simulation_->wetness() : 0.0f});
        settings_.material_params = &materials_->params();
        const glm::vec3 viewpoint = camera.view_position();
        if (main_visibility_) {
            main_visibility_->update({viewpoint.x, viewpoint.y, viewpoint.z}, to_array(projection * view));
            // A camera in a wall (the feeding camera goes through them, as
            // the original's does) would see every cluster and draw the
            // whole map: it sees what the player's eyes see instead.
            if (main_visibility_->sees_all_clusters() && walking_ && simulation_->player()) {
                main_visibility_->update(simulation_->player()->eye(), to_array(projection * view));
            }
            // What each monitor's camera sees: its characters are animated
            // too (record() draws its picture), as a haven's newscaster.
            const auto& monitors = world_->monitors();
            while (monitor_visibility_.size() < monitors.size()) {
                auto& m = monitor_visibility_.emplace_back(std::make_unique<formats::ViewVisibility>(bsp_));
                for (const formats::BspAreaPortal& portal : bsp_.area_portals) {
                    const auto it = simulation_->portals().find(portal.key);
                    m->set_portal_open(portal.key, !area_portals_ || (it != simulation_->portals().end() && it->second));
                }
            }
            monitor_seen_.clear();
            for (std::size_t i = 0; i < monitors.size(); ++i) {
                const render::MonitorView& m = monitors[i];
                const glm::vec3 eye(m.origin[0], m.origin[1], m.origin[2]);
                const glm::vec3 at(m.look_at[0], m.look_at[1], m.look_at[2]);
                glm::mat4 p = glm::perspective(glm::radians(m.fov), 1.0f, 2.0f, 65536.0f);
                p[1][1] *= -1.0f;
                monitor_visibility_[i]->update(m.origin, to_array(p * glm::lookAt(eye, at, glm::vec3(0, 0, 1))));
                monitor_seen_.push_back(monitor_visibility_[i].get());
            }
        }
        lap("draw: visibility");
        if (characters_) {
            // The damage numbers due, from the victims' eyes, sized by how
            // far the view is.
            {
                const glm::vec3 from = camera.view_position();
                floaters_.update(
                    time,
                    [this](sim::EntityId id) -> std::optional<formats::Vec3> {
                        const sim::Entity* e = simulation_->entity(id);
                        if (!e || e->removed()) {
                            return std::nullopt;
                        }
                        const formats::Vec3 p = e->position();
                        return formats::Vec3{p[0], p[1], p[2] + 64.0f};
                    },
                    [this](sim::EntityId id) {
                        const sim::Character* c = simulation_->character(id);
                        const int whole = c ? c->current("Max_Health") : 0;
                        return whole > 0 ? std::clamp(sim::hit_points(*c) * 100 / whole, 0, 100) : 0;
                    },
                    {from.x, from.y, from.z});
                floaters_drawn_ = floaters_.drawn(time);
            }
            update_call();
            const sim::Player* staged = simulation_->player();
            staged_ = staged_ && (simulation_->player_controller() != sim::kNoEntity ||
                                  simulation_->camera_override().has_value() || shot_body_ == true);
            if (staged_ && body_ && staged) {
                // In a scene the body is where the controller NPC has the
                // player, seen from wherever the view is; but not from
                // inside its own head, where sp_giovanni_5's shot ends
                // (footage of the original shows nothing of it there).
                body_->feet = staged->feet();
                body_->yaw = staged->facing();
                const auto eye = staged->eye();
                const glm::vec3 e(eye[0], eye[1], eye[2]);
                const auto track = simulation_->camera_override();
                if (track && track->position) {
                    // A camera track has the view: client.dll's fade
                    // (0x100ff4f2) measures the arm's length taken towards
                    // the track camera's distance from where the arm puts
                    // the camera, by the track's weight unsmoothed (CInput
                    // +0x100, m_flCameraOverrideFadeStartTime and ...Duration,
                    // 0x100fcba7); from first person, w x its distance from the eyes.
                    const float arm = glm::length(third_person_arm_);
                    const glm::vec3 at((*track->position)[0], (*track->position)[1], (*track->position)[2]);
                    const float gap = arm + track->weight * (glm::length(at - (e + third_person_arm_)) - arm);
                    body_->alpha = game::camera_body_fade(gap, third_person_.settings(), true);
                } else {
                    // A controller NPC has the player (the original draws
                    // that NPC, not the player) or a track only aims the
                    // view: fading within 32 units of the eyes, OpenBL's measure.
                    const float gap = glm::length(camera.view_position() - e);
                    body_->alpha = std::clamp((gap - 16.0f) / 16.0f, 0.0f, 1.0f);
                }
            } else if (body_ && staged && feed_blend_ > 0.0f && third_person_.body_visible()) {
                // The feeding camera has the view: the body fades as that
                // camera nears the eyes (cam_fadestart, cam_fadeend), not as
                // the third-person arm does, which a wall behind the player
                // squeezes in to nothing while the feeding camera circles
                // out (a feed in sm_beachhouse_1's back room left the player
                // unseen).
                const auto eye = staged->eye();
                const float gap = glm::length(camera.view_position() - glm::vec3(eye[0], eye[1], eye[2]));
                const float near = game::camera_body_fade(gap, third_person_.settings(), session_.dialogue() != nullptr);
                body_->alpha = near * obfuscate_look_.alpha();
                body_cover_ = near * obfuscate_look_.hidden();
            }
            characters_->set_player_body(walking_ ? body_ : std::nullopt, time);
            std::optional<render::ViewModel> view_model = view_model_;
            if (view_model && view_model_at_view_) {
                // The lockpick's: at the view as drawn this frame (the lock's camera).
                view_model->eye = {camera.position.x, camera.position.y, camera.position.z};
                view_model->yaw = camera.yaw;
                view_model->pitch = -camera.pitch;
                // Not drawn while that camera flies to the lock (client.dll
                // 0x100019a0). It plays on unseen, so the hands show up
                // mid-pick as the camera stops (footage of the original's
                // tutorial: no hands for the half second of the flight).
                view_model->hidden = !shot_view_model_;
            }
            characters_->set_view_model(walking_ && !staged_ ? view_model : std::nullopt, time);
            // The bosses changing shape (sim::Npc's TransformModel): how far along.
            for (const auto& [boss, twin] : shape_changes_) {
                if (const auto* npc = dynamic_cast<const sim::Npc*>(simulation_->entity(boss));
                    npc && npc->transform_start() >= 0) {
                    characters_->set_shape_change(
                        static_cast<std::int32_t>(boss), static_cast<std::int32_t>(twin),
                        static_cast<float>((simulation_->time() - npc->transform_start()) / sim::Npc::kTransformTime));
                }
            }
            lap("draw: characters before update");
            characters_->set_blink_centre(simulation_->player() ? std::optional(simulation_->player()->origin())
                                                                : std::nullopt);
            characters_->update(time, main_visibility_.get(), monitor_seen_);
            lap("draw: characters update");
            update_gaze(time);
            handle_anim_events(time);
            update_ragdolls(time);
            update_blood_pools(time);
            set_view_frame(camera, projection);
            update_character_effects(time);
            update_scripted_particles(time);
            update_inspection_glints(time);
            update_torch_flames(time);
            lap("draw: gaze, events, ragdolls, effects");
        }
        // Models lit by styled lights follow them (as the world's lightmaps do).
        auto& styles = frame_styles_;
        styles = light_styles_->values(time);
        for (std::size_t s = sim::kFirstSwitchableStyle; s < styles.size(); ++s) {
            // Switched by entity I/O, and given patterns (SetPattern).
            styles[s] = simulation_->light_style_value(s, simulation_->time());
        }
        if (!settings_.light_styles) {
            std::fill(styles.begin() + 1, styles.end(), 0.0f);
        }
        settings_.style_values = &styles;
        if (props_) {
            props_->update_lighting(styles);
        }
        if (characters_) {
            characters_->update_lighting(styles);
        }
        // Rain follows the player (attach type 11), not the third-person
        // camera: swinging round the player dragged the drops sideways.
        particles_->update(time, {camera.position.x, camera.position.y, camera.position.z});
        update_rain(camera.position, time);
        update_footsteps(camera.position, time);
        update_wet_characters(time);
        update_glass(time, {viewpoint.x, viewpoint.y, viewpoint.z});
        update_moving_lights(time);
        frame_lights_ = dynamic_lights_.at(time, {viewpoint.x, viewpoint.y, viewpoint.z}, render::DynamicLights::Lit::World);
        frame_model_lights_ =
            dynamic_lights_.at(time, {viewpoint.x, viewpoint.y, viewpoint.z}, render::DynamicLights::Lit::Models);
        // The static props' fade follows the main camera in every view, as in the original.
        if (props_ && prop_fade_) {
            props_->update_fades({viewpoint.x, viewpoint.y, viewpoint.z});
        }
        // The models' levels of detail, from the main camera (each monitor
        // picks its own as record() draws it).
        lod_view_.eye = {viewpoint.x, viewpoint.y, viewpoint.z};
        lod_view_.metric_scale =
            100.0f / std::max(static_cast<float>(device_.frame_height()) * std::abs(projection[1][1]), 1e-3f);
        record_.lod = lod_view_;
        if (props_) {
            props_->update_lods(lod_view_);
        }
        if (characters_) {
            characters_->update_lods(lod_view_);
        }
        lap("draw: lights, particles, fades");
        // Celerity's motion blur (client.dll's CViewRender::DrawMotionBlur,
        // docs/RENDERING.md#screen-feedback): while the player's
        // Fx_Motion_Trail is on, the last frame drawn over the new one,
        // zoomed in by (0.005 + 0.025 x) x cl_overlay_celerity_expand_scale
        // (0.5) and at (0.5 + 0.2 x) x cl_overlay_celerity_intensity_scale
        // (0.3), x being (the level - 1) / 8.
        // Obfuscate's (CViewRender::DrawObfuscateOverlay): its
        // effects/Obfuscate_overlay, blurred by cl_overlay_obfuscate_blur
        // (0.002), at cl_overlay_obfuscate_scale (0.6) times how far under
        // cover the player is (game::ObfuscateLook). One overlay a frame:
        // Obfuscate's over Celerity's.
        // Blood Shield's (CViewRender::DrawBloodshieldOverlay, 0x101a00a0):
        // while the player's HealthBuffer is 1 or more, its
        // effects/Bloodshield_overlay at cl_overlay_bloodshield_scale (0.6),
        // blurred by cl_overlay_bloodshield_blur (0.002); over Celerity's,
        // under Obfuscate's.
        const sim::Player* player = simulation_->player();
        const sim::Character* sheet = walking_ && player ? player->character() : nullptr;
        const int trail = sheet ? sheet->fx("Fx_Motion_Trail") : 0;
        // Obfuscate's (CViewRender::DrawObfuscateOverlay, 0x1019fea0): its
        // effects/Obfuscate_overlay at cl_overlay_obfuscate_scale (0.6)
        // times how far under cover the player is, so none while the cover
        // is broken.
        const float hidden = sheet ? obfuscate_look_.hidden() : 0.0f;
        // The world's lightmaps under Auspex, Protean and Obfuscate's cover
        // (docs/RENDERING.md#night-vision).
        settings_.night_vision = sheet ? static_cast<float>(game::night_vision(sheet->current("Active_Auspex"),
                                                                              sheet->current("Active_Protean") > 0, hidden))
                                       : 0.0f;
        const bool shielded = sheet && sheet->current("HealthBuffer") >= 1;
        // And its body's highlight (highlights/Bloodshield_character: a
        // Refract material, tint 0.6 0 0 with a red reflection): the body
        // multiplied by that tint, its own lit red added back as the sheen.
        // Struck, it shows brighter for a fifth of a second
        // (highlights/Bloodshield_Hit_character: tint 1.3 0 0, reflection
        // 3 0 0; render fx 0x25, back to 0x24: sim::World::note_struck).
        using Flash = sim::World::StruckFlash;
        const Flash flash = sheet ? simulation_->struck_flash(player->id()) : Flash::None;
        const int shield_look = !shielded ? 0 : flash == Flash::BloodShield ? 2 : 1;
        // (Drawn as the original does, refracting what is behind the body,
        // in the pass below; until 2026-12-07 OpenBL tinted the body red in
        // its place.)
        record_.body_shielded = shield_look;
        // NPCs shielded show the same (render fx 0x24, 0x25 struck): the
        // Blood Guardian's own Blood Shield, kept for good by its
        // Forced_BloodShield (sim::impact_blood_shield).
        record_.shielded_npcs.clear();
        const std::vector<sim::EntityId>& npcs = simulation_->ids_of<sim::Npc>(); // Only NPCs have sheets.
        for (std::size_t i = 0; characters_ && i < npcs.size(); ++i) {
            const sim::EntityId id = npcs[i];
            const sim::Entity* e = simulation_->entity(id);
            const sim::Character* c = (!player || id != player->id()) && !e->hidden() && !e->removed()
                                          ? simulation_->character(id)
                                          : nullptr;
            if (c && !sim::dead(*c) && sim::impact_blood_shield(*c)) {
                record_.shielded_npcs.push_back({static_cast<std::int32_t>(id), simulation_->struck_flash(id) == Flash::BloodShield});
            }
        }
        // Fortitude's (docs/scripting/disciplines.md#fortitude): a character
        // struck while it is at work is drawn again in
        // highlights/Fortitude_Hit_character for that fifth of a second
        // (render fx 0x1a; client.dll 0x10093058): the player's body and
        // any NPC's.
        if (characters_) {
            std::set<sim::EntityId> hard;
            for (const sim::EntityId id : simulation_->struck_flashing()) {
                if (simulation_->struck_flash(id) == Flash::Fortitude) {
                    hard.insert(id);
                }
            }
            const auto body = [&](sim::EntityId id) {
                return player && id == player->id() ? render::CharacterRenderer::kPlayerBody : static_cast<std::int32_t>(id);
            };
            for (const sim::EntityId id : fortitude_struck_) {
                if (!hard.contains(id)) {
                    characters_->set_material_override(body(id), {});
                }
            }
            for (const sim::EntityId id : hard) {
                if (!fortitude_struck_.contains(id)) {
                    characters_->set_material_override(body(id), "highlights/fortitude_hit_character");
                }
            }
            fortitude_struck_ = std::move(hard);
            // Auspex's focus: the one looked at drawn again in
            // highlights/insight at a quarter of the amount
            // (CViewRender::DrawInsightModel, 0x1019fb50: ForcedMaterialOverride,
            // SetBlend), not while Celerity's trail is on (+0x1074). A
            // Fortitude flash has the body first.
            std::optional<sim::EntityId> focus;
            if (sheet && trail <= 0 && insight_.amount() > 0.0f && insight_.target() &&
                !fortitude_struck_.contains(*insight_.target())) {
                focus = *insight_.target();
            }
            if (insight_body_ && insight_body_ != focus && !fortitude_struck_.contains(*insight_body_)) {
                characters_->set_material_override(body(*insight_body_), {});
            }
            if (focus) {
                characters_->set_material_override(body(*focus), "highlights/insight", insight_.amount() * 0.25f);
            }
            insight_body_ = focus;
        }
        // The beams shown (env_beam's, and the guns' tracers): the same in
        // every view of the frame.
        record_.beams.clear();
        if (beams_ && simulation_) {
            const std::vector<sim::EntityId>& ids = simulation_->ids_of<sim::EnvBeam>();
            for (std::size_t i = 0; i < ids.size(); ++i) {
                const auto* beam = static_cast<const sim::EnvBeam*>(simulation_->entity(ids[i]));
                if (const auto b = beam->view(*simulation_)) {
                    record_.beams.push_back({{b->start[0], b->start[1], b->start[2]}, {b->end[0], b->end[1], b->end[2]},
                                             b->width, b->noise, b->color, b->material, b->scroll, b->shade_start,
                                             b->shade_end});
                }
            }
            tracer_beams(settings_.time, record_.beams);
        }
        record_.projection = projection;
        record_.view = view;
        record_.viewpoint = viewpoint;
        record_.time = time;
        record_.panel = panel_;
        record_.trail = trail;
        record_.hidden = hidden;
        record_.insight = sheet ? insight_.amount() : 0.0f;
        record_.shielded = shielded;
        record_.body_cover = body_cover_;
        record_.red = red_vision();
        record_.view_model_cover = view_model_.has_value() && !staged_ && !third_person_.body_visible();
        lap("draw: overlays, beams");
    }

    void record(rhi::CommandList& cmd) override {
        const FrameRecord& r = record_;
        Profile::Lap lap;
        if (cubemaps_pending_) {
            cubemaps_pending_ = draw_cubemaps(cmd, r.lod);
            lap("draw: cubemaps");
        }
        // Character shadows' silhouettes, for the shadows the main view can see.
        if (characters_) {
            render::CharacterDrawSettings shadow_settings{settings_.light_scale, settings_.fullbright,
                                                          &materials_->params()};
            shadow_settings.visibility = main_visibility_.get();
            characters_->draw_shadow_textures(cmd, shadow_settings);
        }
        lap("draw: shadow textures");
        settings_.smooth_lightmaps = r.smooth_lighting;
        // Monitor pictures first: each camera's view into its monitor's render
        // target, without monitor screens (a target is never drawn while sampled).
        // Each picks its models' levels of detail from its own camera, as the
        // original's views do: StudioRender's choice takes r_origin (engine.dll
        // 0x200a688e), which CRender::ViewSetup3D (0x20078ea0) sets for every
        // view drawn, the monitors' (client.dll's DrawHighEndMonitors,
        // 0x101919e0) too. (The Mandarin, 1,500 units from Johnny, is about 60
        // from the camera that shows him on Johnny's TV.)
        const bool monitor_lods = r.lod.enabled && !world_->monitors().empty();
        for (const render::MonitorView& monitor : world_->monitors()) {
            const glm::vec3 eye(monitor.origin[0], monitor.origin[1], monitor.origin[2]);
            const glm::vec3 at(monitor.look_at[0], monitor.look_at[1], monitor.look_at[2]);
            glm::mat4 monitor_projection = glm::perspective(glm::radians(monitor.fov), 1.0f, 2.0f, 65536.0f);
            monitor_projection[1][1] *= -1.0f; // Vulkan clip space has +Y down.
            if (monitor_lods) {
                render::LodView lod = r.lod;
                lod.eye = monitor.origin;
                lod.metric_scale = 100.0f / std::max(static_cast<float>(monitor.target->texture().desc().height) *
                                                         std::abs(monitor_projection[1][1]),
                                                     1e-3f);
                if (props_) {
                    props_->update_lods(lod);
                }
                if (characters_) {
                    characters_->update_lods(lod);
                }
            }
            const float black[4] = {0, 0, 0, 1};
            cmd.begin_render_target(*monitor.target, black);
            View v{monitor_projection, monitor_projection, glm::lookAt(eye, at, glm::vec3(0, 0, 1)), eye};
            v.monitors = v.water = false;
            draw_view(cmd, v);
            cmd.end_render_target();
        }
        if (monitor_lods) {
            // The main camera's back for the views after.
            if (props_) {
                props_->update_lods(r.lod);
            }
            if (characters_) {
                characters_->update_lods(r.lod);
            }
        }
        lap("draw: monitors");
        // Lamp shadows (OpenBL's; docs/RENDERING.md#lamp-shadows): the
        // lamps' depth maps of the props, before anything reads them (each
        // map drawn once even with the option off, so every bind group's
        // holds a depth).
        settings_.lamp_shadows = nullptr;
        if (world_ && props_) {
            if (!lamp_shadows_) {
                lamp_shadows_ = std::make_unique<render::LampShadows>(device_, world_->lamp_shadow_targets());
            }
            std::vector<render::LampShadows::Lamp> lamps;
            if (r.lamp_shadows && !r.holy_light) {
                lamps = pick_shadow_lamps(r.viewpoint, r.time);
            }
            lamp_shadows_->draw(cmd, lamps,
                                [&](rhi::CommandList& c, const std::array<float, 16>& vp, const formats::Vec3& origin,
                                    float reach) { props_->draw_shadow_casters(c, vp, origin, reach); });
            if (!lamps.empty()) {
                settings_.lamp_shadows = &lamp_shadows_->rows();
            }
        }
        lap("draw: lamp shadows");
        draw_panel(cmd, r.time); // A UI panel's model (the inventory's, the character screen's).
        settings_.enhanced_water = r.enhanced_water;
        settings_.water_targets =
            water_targets_ && draw_water_targets(cmd, r.projection, r.view, r.viewpoint, r.time);
        lap("draw: panel, water");
        View main{r.projection, r.projection, r.view, r.viewpoint};
        main.holy_light = r.holy_light ? &*r.holy_light : nullptr;
        main.occlusion = r.occlusion;
        main.shafts = r.shafts && !main.holy_light && world_ && update_shafts(r.projection * r.view, r.viewpoint, r.time);
        main.rain = r.enhanced_rain && r.rain.intensity > 0.0f && r.rain.grid != nullptr && !main.holy_light;
        main.flash = r.enhanced_rain ? r.rain.flash : 0.0f;
        main.soft = r.soft_particles;
        main.glass = r.glass;
        if (!r.glass) {
            glass_scene_.reset();
        }
        main.wet = (r.wet_reflections || r.puddles) && r.wet > 0.0f && r.rain.grid != nullptr && !main.holy_light
                       ? r.wet
                       : 0.0f;
        main.floors = r.floor_reflections && !main.holy_light && world_ && world_->has_floor_gloss();
        main.dust = r.dust && !main.holy_light && world_;
        // An eye under water sees everything through the water's fog.
        if (const auto water = underwater(r.viewpoint)) {
            const render::RenderMaterial& m = *water->material;
            main.fog = render::Fog::underwater(m.fog_color, m.fog_start, m.fog_end, water->z, r.viewpoint.z);
        }
        // Refracting particles (Obfuscate's broken cover:
        // docs/PARTICLES.md#refracting) need the frame's copy too; whether
        // there are any is known once a view is drawn, so the frame after.
        if (r.trail > 0 || r.hidden > 0.0f || r.shielded || r.insight > 0.0f || !r.shielded_npcs.empty() ||
            particles_refracting_ || r.red) {
            if (!feedback_) {
                feedback_ = std::make_unique<render::ScreenFeedback>(device_);
            }
            const float black[4] = {0, 0, 0, 1};
            const bool sampled = r.occlusion || main.shafts || main.wet > 0.0f || main.floors || main.soft || main.glass;
            const rhi::RenderTarget& scene = feedback_->scene(sampled, r.tone_mapping);
            main.depth_target = sampled ? &scene : nullptr;
            cmd.begin_render_target(scene, black);
            draw_view(cmd, main);
            cmd.end_render_target();
            particles_refracting_ = particles_->has_refracting();
            // What refracts the frame: it is copied, and they are drawn on
            // into the scene (which keeps its depth) from the copy, in the
            // original's order (CViewRender, client.dll 0x1019a31f): the
            // particles, then Obfuscate's highlights. Blood Shield's
            // highlight is a Refract material over the body the same way
            // (render fx 0x24; struck, 0x25's brighter
            // highlights/Bloodshield_Hit_character).
            const bool bodies = (r.body_shielded != 0 || !r.shielded_npcs.empty() || r.hidden > 0.0f) && characters_;
            if (bodies || particles_refracting_) {
                const rhi::Texture& behind = feedback_->copy_scene(cmd);
                const float w = static_cast<float>(behind.desc().width), h = static_cast<float>(behind.desc().height);
                cmd.resume_render_target(scene);
                if (particles_refracting_) {
                    particles_->draw_refracting(cmd, behind);
                }
                if (bodies && r.body_shielded != 0) {
                    characters_->draw_refraction(cmd, render::CharacterRenderer::kPlayerBody,
                                                 r.body_shielded == 2 ? "highlights/Bloodshield_Hit_character"
                                                                     : "highlights/Bloodshield_character",
                                                 behind, w, h);
                }
                if (bodies) {
                    for (const auto& [body, hit] : r.shielded_npcs) {
                        characters_->draw_refraction(cmd, body,
                                                     hit ? "highlights/Bloodshield_Hit_character"
                                                         : "highlights/Bloodshield_character",
                                                     behind, w, h);
                    }
                }
                // Obfuscate's cover: highlights/Obfuscate_character (a
                // Refract material: what is behind, rippled) over the
                // player's body and what it holds, or the view model and
                // its hands, by how far under cover the player is
                // (CViewRender::DrawObfuscatedEntities, 0x1019a560, and
                // C_BaseViewModel::DrawModel, 0x100aba00).
                if (bodies && r.hidden > 0.0f) {
                    if (r.body_cover > 0.0f) {
                        characters_->draw_refraction(cmd, render::CharacterRenderer::kPlayerBody,
                                                     "highlights/Obfuscate_character", behind, w, h, r.body_cover, true);
                    }
                    if (r.view_model_cover) {
                        characters_->draw_refraction(cmd, render::CharacterRenderer::kViewModel,
                                                     "highlights/Obfuscate_character", behind, w, h, r.hidden, true);
                    }
                }
                cmd.end_render_target();
            }
            if (r.hidden > 0.0f) {
                feedback_->combine(cmd, 0.0f, 0.6f * r.hidden, 0.002f, overlay_mask("obfuscate_overlay"));
            } else if (r.shielded) {
                feedback_->combine(cmd, 0.0f, 0.6f, 0.002f, overlay_mask("bloodshield_overlay"));
            } else if (r.trail == 0 && r.insight > 0.0f) {
                // Auspex's focus (CViewRender::DrawInsightBlur, 0x1019fa30):
                // effects/insight_blur at the amount (at most 0.99), blurred
                // by 0.004, after Blood Shield's in the original's order.
                feedback_->combine(cmd, 0.0f, std::min(r.insight, 0.99f), 0.004f);
            } else if (r.trail == 0) {
                feedback_->combine(cmd, 0.0f, 0.0f); // Only shielded NPCs or the red: the view as it is.
            } else {
                const float x = static_cast<float>(std::clamp(r.trail - 1, 0, 4)) * 0.125f;
                feedback_->combine(cmd, (0.005f + 0.025f * x) * 0.5f, (0.5f + 0.2f * x) * 0.3f);
            }
            if (r.bloom) {
                bloom().prepare(cmd, scene.texture(), kBloomThreshold);
            }
            // The red after them all (client.dll 0x1019e000-0x1019e069:
            // the first overlay that draws, then DrawRedVision).
            // Tone mapped, the glow goes in before the curve (OpenBL's).
            feedback_->present(cmd, r.red, r.bloom && r.tone_mapping ? bloom().glow() : nullptr,
                               kBloomStrengthToneMapped);
            if (r.bloom && !r.tone_mapping) {
                bloom().add_glow(cmd, kBloomStrength);
            }
            return;
        }
        if (feedback_) {
            feedback_->reset();
        }
        if (r.bloom || r.occlusion || main.shafts || r.tone_mapping || main.wet > 0.0f || main.floors || main.soft ||
            main.glass) {
            // The view into a target (whose depth ambient occlusion, the
            // light shafts and the wet reflections read; a float one for
            // tone mapping), its glow made from it, then both onto the
            // window, the view tone mapped.
            const float black[4] = {0, 0, 0, 1};
            const bool sampled = r.occlusion || main.shafts || main.wet > 0.0f || main.floors || main.soft || main.glass;
            const rhi::RenderTarget& scene = bloom().scene(sampled, r.tone_mapping);
            main.depth_target = sampled ? &scene : nullptr;
            cmd.begin_render_target(scene, black);
            draw_view(cmd, main);
            cmd.end_render_target();
            particles_refracting_ = particles_->has_refracting();
            if (r.bloom) {
                bloom().prepare(cmd, scene.texture(), kBloomThreshold);
            }
            bloom().present_scene(cmd, r.tone_mapping, r.bloom ? kBloomStrengthToneMapped : 0.0f);
            if (r.bloom && !r.tone_mapping) {
                bloom().add_glow(cmd, kBloomStrength);
            }
            lap("draw: main view");
            return;
        }
        draw_view(cmd, main);
        particles_refracting_ = particles_->has_refracting();
        lap("draw: main view");
    }

private:
    struct View {
        glm::mat4 projection;      // For the sky and the 3D skybox.
        glm::mat4 clip_projection; // For the scene (oblique: clipped at a water surface).
        glm::mat4 view;
        glm::vec3 eye;
        bool monitors = true;
        bool water = true;
        bool sky = true;
        std::optional<render::Fog> fog; // Instead of the world's.
        std::optional<glm::vec3> pvs_eye; // Whose PVS limits what is drawn, if not the eye's.
        bool reflection = false; // The water's reflection: its eye is mirrored (draw_translucent).
        // A cubemap's face (draw_cubemaps): what stays put, without
        // characters, particles, beams or breaking glass.
        bool cubemap = false;
        // The render target being drawn into, made with sampled depth:
        // ambient occlusion goes over the opaque pass, and the light shafts
        // over the view (OpenBL's), as these say.
        const rhi::RenderTarget* depth_target = nullptr;
        bool occlusion = false;
        bool soft = false; // Soft particles (OpenBL's), from the depth of depth_target.
        bool glass = false; // Realistic glass (OpenBL's), from depth_target's view and depth.
        bool shafts = false; // shaft_draw_'s lights.
        // Enhanced rain (OpenBL's): record_.rain over the view, and the sky's
        // lightning flash this strong.
        bool rain = false;
        float flash = 0.0f;
        // Wet reflections and puddles (OpenBL's): the ground this wet
        // (0..1) mirrors what is over it, where record_.rain.grid says rain
        // falls (as record_ has them).
        float wet = 0.0f;
        // Floor reflections (OpenBL's): polished floors mirror what is over
        // them (WorldRenderer::draw_floor_gloss's mask), wet or not.
        bool floors = false;
        bool dust = false; // Dust in the light (OpenBL's; draw_dust).
        // Bach's holy light's rays: the holylight sky box and these in place of the scene.
        const std::vector<game::GodLightRay>* holy_light = nullptr;
    };

    // Sharp reflections (OpenBL's; docs/RENDERING.md#cubemaps-drawn-from-the-map):
    // each of the map's cubemaps drawn again from where the map compiler drew
    // it, six 90-degree views into its faces and its mips made from them,
    // before anything else in the map's first frame, or first few: kCubemapsPerFrame
    // at a time, as a frame's shader data has an end (43 at once ran past it in
    // Bloodlines Prelude II's hospital). True while some are left; they show
    // the stored ones until then. Each view picks its
    // models' levels of detail from its own eye, as a monitor's does.
    // Reflective surfaces in these views show the stored cubemaps scaled up.
    bool draw_cubemaps(rhi::CommandList& cmd, const render::LodView& main_lod) {
        if (!cubemap_target_) {
            return false;
        }
        const std::vector<render::MaterialSystem::MapCubemap> cubes = materials_->map_cubemaps();
        // Each face looks along its axis, its up the opposite of the axis its
        // rows run along (the cube faces' convention: +X, -X, +Y, -Y, +Z, -Z).
        static constexpr std::array<std::array<glm::vec3, 2>, 6> kFaces{{{glm::vec3(1, 0, 0), glm::vec3(0, 1, 0)},
                                                                          {glm::vec3(-1, 0, 0), glm::vec3(0, 1, 0)},
                                                                          {glm::vec3(0, 1, 0), glm::vec3(0, 0, -1)},
                                                                          {glm::vec3(0, -1, 0), glm::vec3(0, 0, 1)},
                                                                          {glm::vec3(0, 0, 1), glm::vec3(0, 1, 0)},
                                                                          {glm::vec3(0, 0, -1), glm::vec3(0, 1, 0)}}};
        glm::mat4 projection = glm::perspective(glm::radians(90.0f), 1.0f, 2.0f, 65536.0f);
        projection[1][1] *= -1.0f; // Vulkan clip space has +Y down.
        const bool lods = main_lod.enabled;
        const auto start = std::chrono::steady_clock::now();
        const std::size_t first = cubemaps_drawn_;
        cubemaps_drawn_ = std::min(first + kCubemapsPerFrame, cubes.size());
        for (std::size_t i = first; i < cubemaps_drawn_; ++i) {
            const render::MaterialSystem::MapCubemap& cube = cubes[i];
            const glm::vec3 eye(cube.origin[0], cube.origin[1], cube.origin[2]);
            if (lods) {
                render::LodView lod = main_lod;
                lod.eye = cube.origin;
                lod.metric_scale =
                    100.0f / std::max(static_cast<float>(cubemap_target_->texture().desc().height), 1.0f);
                if (props_) {
                    props_->update_lods(lod);
                }
                if (characters_) {
                    characters_->update_lods(lod);
                }
            }
            for (std::uint32_t f = 0; f < 6; ++f) {
                const float black[4] = {0, 0, 0, 1};
                cmd.begin_render_target(*cubemap_target_, black);
                View v{projection, projection, glm::lookAt(eye, eye + kFaces[f][0], kFaces[f][1]), eye};
                v.monitors = v.water = false;
                v.cubemap = true;
                draw_view(cmd, v);
                cmd.end_render_target();
                cmd.copy_to_cube_face(*cubemap_target_, *cube.texture, f);
            }
            cmd.generate_mips(*cube.texture);
        }
        if (lods) {
            if (props_) {
                props_->update_lods(main_lod);
            }
            if (characters_) {
                characters_->update_lods(main_lod);
            }
        }
        std::cout << "cubemaps: " << cubemaps_drawn_ - first << " of " << cubes.size() << " drawn at " << cubemap_target_->texture().desc().width << " ("
                  << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count()
                  << " ms to record)\n";
        return cubemaps_drawn_ < cubes.size();
    }

    // The water's reflection (the scene mirrored about the surface, only what
    // is above it, drawn mirrored left to right so the triangle winding is
    // unchanged) and refraction (the scene below the surface, in the water's
    // fog), drawn without water or monitors. As in the original, one pair of
    // targets serves all water: it is drawn for the nearest plane in view.
    // Returns false if no water is in view.
    // The water the eye is in, from its BSP leaf: the surface height and the
    // water material (its fog). Empty above water.
    struct Underwater {
        float z = 0;
        const render::RenderMaterial* material = nullptr;
    };
    std::optional<Underwater> underwater(const glm::vec3& eye) {
        if (bsp_.leafs.empty() || bsp_.nodes.empty()) {
            return std::nullopt;
        }
        const formats::BspLeaf& leaf = bsp_.leafs[bsp_.leaf_at({eye.x, eye.y, eye.z})];
        if (!(leaf.contents & formats::contents::Water) || leaf.water_data < 0 ||
            static_cast<std::size_t>(leaf.water_data) >= bsp_.leaf_water.size()) {
            return std::nullopt;
        }
        const formats::BspLeafWater& w = bsp_.leaf_water[static_cast<std::size_t>(leaf.water_data)];
        if (w.texinfo < 0 || static_cast<std::size_t>(w.texinfo) >= bsp_.texinfos.size()) {
            return std::nullopt;
        }
        const std::int32_t texdata = bsp_.texinfos[static_cast<std::size_t>(w.texinfo)].texdata;
        if (texdata < 0 || static_cast<std::size_t>(texdata) >= bsp_.texdatas.size()) {
            return std::nullopt;
        }
        const render::RenderMaterial& m = materials_->material(bsp_.texdatas[static_cast<std::size_t>(texdata)].material);
        if (!m.water || eye.z >= w.surface_z) {
            return std::nullopt;
        }
        return Underwater{w.surface_z, &m};
    }

    bool draw_water_targets(rhi::CommandList& cmd, const glm::mat4& projection, const glm::mat4& view,
                            const glm::vec3& eye, float time) {
        settings_.refraction_depth = {};
        settings_.water_lamps = nullptr;
        world_->create_water_targets(device_.frame_width(), device_.frame_height());
        if (!world_->water_reflection()) {
            return false;
        }
        const glm::mat4 view_projection = projection * view;
        // What the main view will see (its eye and frustum, as draw_view
        // finds them): water in no cluster of its PVS is behind the world,
        // and the original looks only at water leaves in the PVS
        // (engine.dll 0x20081470 skips nodes not marked visible this frame).
        const formats::ViewVisibility* seen = view_visibility({eye.x, eye.y, eye.z}, to_array(view_projection));
        const auto in_pvs = [&](const render::WaterPlane& plane) {
            return !seen || plane.everywhere || seen->sees_all_clusters() ||
                   std::any_of(plane.clusters.begin(), plane.clusters.end(),
                               [&](std::int32_t c) { return seen->cluster(c); });
        };
        const render::WaterPlane* nearest = nullptr;
        float nearest_distance = 0.0f;
        for (const render::WaterPlane& plane : world_->water_planes()) {
            if (plane.skybox || (plane.enhanced && !settings_.enhanced_water) ||
                !box_visible(view_projection, plane.mins, plane.maxs) || !in_pvs(plane)) {
                continue;
            }
            float d2 = 0.0f;
            for (int k = 0; k < 3; ++k) {
                const float d = eye[k] - std::clamp(eye[k], plane.mins[k], plane.maxs[k]);
                d2 += d * d;
            }
            if (!nearest || d2 < nearest_distance) {
                nearest = &plane;
                nearest_distance = d2;
            }
        }
        if (!nearest) {
            return false;
        }
        const render::WaterPlane& plane = *nearest;
        const bool above = eye.z >= plane.z;
        const float black[4] = {0, 0, 0, 1};
        cmd.begin_render_target(*world_->water_reflection(), black);
        {
            // Mirror about z = plane.z; the flip of x restores the winding.
            // From above: what is above the surface. From below: what is below
            // it (seen at grazing angles), all of it under water.
            glm::mat4 mirror(1.0f);
            mirror[2][2] = -1.0f;
            mirror[3][2] = 2.0f * plane.z;
            const glm::mat4 flipped = glm::scale(glm::mat4(1.0f), glm::vec3(-1, 1, 1)) * projection;
            const glm::mat4 mirrored_view = view * mirror;
            const glm::vec4 keep = above ? glm::vec4(0, 0, 1, -plane.z) : glm::vec4(0, 0, -1, plane.z);
            View v{flipped, oblique_projection(flipped, plane_in_view(mirrored_view, keep)), mirrored_view,
                   glm::vec3(eye.x, eye.y, 2.0f * plane.z - eye.z)};
            v.monitors = v.water = false;
            v.sky = above;
            v.pvs_eye = eye; // The mirrored eye is often inside solid; the reflection shows what the eye sees.
            v.reflection = true;
            if (!above && plane.fog_material) {
                // The whole mirrored path is under water: a surface far above counts every point as below it.
                const render::RenderMaterial& m = *plane.fog_material;
                v.fog = render::Fog::underwater(m.fog_color, m.fog_start, m.fog_end, 1e9f, v.eye.z);
            }
            draw_view(cmd, v);
        }
        cmd.end_render_target();

        cmd.begin_render_target(*world_->water_refraction(), black);
        // What lies past the surface: below it from above, above it from below.
        // A unit of overlap keeps the shore line closed.
        const glm::vec4 keep = above ? glm::vec4(0, 0, -1, plane.z + 1.0f) : glm::vec4(0, 0, 1, 1.0f - plane.z);
        const glm::mat4 refraction_projection = oblique_projection(projection, plane_in_view(view, keep));
        View v{projection, refraction_projection, view, eye};
        v.monitors = v.water = false;
        v.sky = !above;
        if (above && plane.fog_material) {
            const render::RenderMaterial& m = *plane.fog_material;
            v.fog = render::Fog::underwater(m.fog_color, m.fog_start, m.fog_end, plane.z, eye.z);
        }
        draw_view(cmd, v);
        cmd.end_render_target();
        if (settings_.enhanced_water) {
            // Enhanced water (OpenBL's; docs/RENDERING.md#enhanced-water):
            // the refraction's depth row, so the water knows how deep it is,
            // and the lamps over this plane that glint off it.
            const glm::mat4& p = refraction_projection;
            settings_.refraction_depth = {p[0][2], p[1][2], p[2][2], p[3][2], p[0][0], p[1][1]};
            if (above) {
                update_water_lamps(view_projection, eye, plane.z, time);
                settings_.water_lamps = &water_lamps_;
            }
        }
        return true;
    }

    // The lamps that glint off enhanced water at height `z` (OpenBL's;
    // docs/RENDERING.md#enhanced-water): those game::ShaftLights picks over
    // the water whose mirror images are in view, near the eye and in its
    // PVS, faded in and out as they come and go. Their strength without their style, as for the light shafts.
    void update_water_lamps(const glm::mat4& view_projection, const glm::vec3& eye, float z, float time) {
        const formats::ViewVisibility* seen = view_visibility({eye.x, eye.y, eye.z}, to_array(view_projection));
        // A lamp glints where its mirror image is: those whose image about
        // the surface is on the screen (or near its edge), over the water,
        // in the eye's PVS.
        const auto glints = [&](const formats::BspWorldLight& l) {
            if (l.origin[2] <= z + 8.0f || l.origin[2] >= z + kWaterLampHeight || (seen && !seen->cluster(l.cluster))) {
                return false;
            }
            const glm::vec4 clip = view_projection * glm::vec4(l.origin[0], l.origin[1], 2.0f * z - l.origin[2], 1.0f);
            return clip.w > 8.0f && std::abs(clip.x / clip.w) < 1.3f && std::abs(clip.y / clip.w) < 1.3f;
        };
        const std::span<const float> styles =
            settings_.style_values ? std::span<const float>(*settings_.style_values) : std::span<const float>{};
        water_lamp_picks_.update(bsp_.world_lights, {eye.x, eye.y, eye.z}, styles, glints,
                                 water_lamp_clock_ >= 0.0f ? std::clamp(time - water_lamp_clock_, 0.0f, 0.25f) : 0.0f);
        water_lamp_clock_ = time;
        water_lamps_.clear();
        for (const game::ShaftLight& s : water_lamp_picks_.lights()) {
            const formats::BspWorldLight& w = bsp_.world_lights[s.light];
            const float brightest = std::max({w.intensity[0], w.intensity[1], w.intensity[2], 1e-6f});
            const float k = game::shaft_strength(w.intensity) / brightest * s.weight;
            render::WaterLamp l;
            l.origin = {s.origin[0], s.origin[1], s.origin[2]};
            l.color = {w.intensity[0] * k, w.intensity[1] * k, w.intensity[2] * k};
            l.reach = kWaterLampReach;
            water_lamps_.push_back(l);
        }
    }

    void draw_view(rhi::CommandList& cmd, const View& v) {
        const glm::mat4& projection = v.projection;
        const glm::mat4& view = v.view;
        const glm::vec3& eye = v.eye;
        settings_.draw_monitors = v.monitors;
        settings_.draw_water = v.water;
        drawing_reflection_ = v.reflection;
        drawing_cubemap_ = v.cubemap;
        if (v.holy_light) {
            // Blinded by Bach's holy light: client.dll's view render
            // (0x1019dde2) skips the 3D skybox, the visibility, the scene
            // (world, entities, water) and the view model, and draws in
            // their place CViewEffects::RenderHolyLightBox (0x10197800): the
            // holylight sky box round the eye, world-aligned and untinted,
            // then the cone of rays (docs/scripting/bach.md#on-the-players-screen).
            if (!holy_sky_ && !holy_sky_missing_) {
                try {
                    holy_sky_ = std::make_unique<render::SkyRenderer>(device_, *materials_, "holylight");
                } catch (const std::runtime_error& e) {
                    std::fprintf(stderr, "holy light sky box: %s\n", e.what());
                    holy_sky_missing_ = true;
                }
            }
            if (holy_sky_) {
                holy_sky_->draw(cmd, to_array(projection * glm::mat4(glm::mat3(view))));
            }
            if (!god_light_) {
                const std::vector<std::uint32_t> indices = game::GodLightRays::indices();
                god_light_ = std::make_unique<render::GodLightRenderer>(
                    device_, indices, static_cast<std::uint32_t>(game::GodLightRays::kRays * 3));
            }
            god_light_->draw(cmd, to_array(v.clip_projection * view),
                             game::GodLightRays::mesh(*v.holy_light, {eye.x, eye.y, eye.z}));
            return;
        }
        // The sky, 2D and 3D, only where it can be seen from the view's leaf:
        // client.dll's view render (0x1019ddfc) asks the engine's
        // CVRenderView::IsSkyboxVisible of the view origin, and without it
        // draws neither (0x1019de50). From inside solid (noclip) the sky is
        // left out and the view clears to black, as in the original.
        bool sky_seen = v.sky;
        if (sky_seen && !bsp_.leafs.empty() && !bsp_.nodes.empty()) {
            const glm::vec3 from = v.pvs_eye.value_or(eye);
            const std::size_t leaf = bsp_.leaf_at({from.x, from.y, from.z});
            sky_seen = leaf < sky_leaves_.size() && sky_leaves_[leaf];
        }
        if (sky_ && sky_seen) {
            sky_->draw(cmd, to_array(projection * glm::mat4(glm::mat3(view))));
        }
        render::PropDrawSettings prop_settings{settings_.light_scale, settings_.fullbright, &materials_->params()};
        prop_settings.wind = record_.wind;
        // The 3D skybox: its area seen from the sky camera plus the eye / scale,
        // same orientation, with its own fog. As client.dll's
        // CViewRender::Draw3dSkyboxworld (0x1019d600) has it, its near and far
        // planes are the view's divided by the scale, so its depths are those
        // of the world it stands for (P[3][2] / scale: the same depth as at
        // scale times the distance), and the depth is kept: the caller
        // (0x1019de3f) clears neither colour nor depth after it. The world is
        // drawn over it only where nearer than the skybox's scaled-up scenery,
        // so world faces past it (hw_hub_1's dark wall behind the alley's
        // nodraw brush, face 9255) stay hidden behind the skybox's copy.
        // The water views clip the world with an oblique projection whose
        // depths are not the skybox's: there the depth is cleared after it.
        if (const auto& sky = world_->sky_camera(); sky && sky_seen) {
            const glm::vec3 sky_eye = glm::vec3(sky->origin[0], sky->origin[1], sky->origin[2]) + eye / sky->scale;
            glm::mat4 sky_projection = projection;
            sky_projection[3][2] /= sky->scale;
            const auto sm =
                to_array(sky_projection * glm::mat4(glm::mat3(view)) * glm::translate(glm::mat4(1.0f), -sky_eye));
            settings_.camera_position = {sky_eye.x, sky_eye.y, sky_eye.z};
            settings_.skybox = true;
            settings_.dynamic_lights = nullptr;
            settings_.visibility = view_visibility({sky_eye.x, sky_eye.y, sky_eye.z}, sm);
            prop_settings.visibility = settings_.visibility;
            // Fog distances are world units: the skybox is 1/scale size.
            render::Fog sky_fog = sky->fog;
            sky_fog.start /= sky->scale;
            sky_fog.end /= sky->scale;
            settings_.fog = sky_fog;
            prop_settings.skybox = true;
            prop_settings.fog = sky_fog;
            prop_settings.eye = {sky_eye.x, sky_eye.y, sky_eye.z};
            prop_settings.envmaps = settings_.envmaps;
            prop_settings.bumpmaps = settings_.bumpmaps;
            // One after another: so little is drawn here that recording it
            // in parallel took longer (0.15-0.17 -> 0.18-0.19 ms on la_hub_1, ch_hub_1).
            world_->draw_opaque(cmd, sm, settings_);
            if (props_) {
                props_->draw_opaque(cmd, sm, prop_settings);
            }
            if (ropes_) {
                ropes_->draw_opaque(cmd, sm, {sky_eye.x, sky_eye.y, sky_eye.z}, sky_fog, true, record_.wind);
            }
            draw_translucent(cmd, sm, to_array(view), sky_eye, sky_fog, true, sky->scale, prop_settings, nullptr);
            if (v.clip_projection != v.projection) {
                cmd.clear_depth();
            }
            settings_.skybox = false;
            prop_settings.skybox = false;
        }
        // Lightning (enhanced rain's, OpenBL's): the sky as drawn so far
        // lit up; what is drawn on it from here on covers it.
        if (v.flash > 0.0f && sky_seen) {
            rain_renderer().draw_flash(cmd, v.flash);
        }
        const render::Fog fog = v.fog.value_or(world_fog_);
        settings_.camera_position = {eye.x, eye.y, eye.z};
        settings_.fog = fog;
        prop_settings.fog = fog;
        prop_settings.eye = {eye.x, eye.y, eye.z};
        prop_settings.envmaps = settings_.envmaps;
        prop_settings.bumpmaps = settings_.bumpmaps;
        const auto m = to_array(v.clip_projection * view);
        const glm::vec3 pvs_eye = v.pvs_eye.value_or(eye);
        settings_.visibility = view_visibility({pvs_eye.x, pvs_eye.y, pvs_eye.z}, m);
        prop_settings.visibility = settings_.visibility;
        settings_.dynamic_lights = &frame_lights_;
        prop_settings.dynamic_lights = &frame_model_lights_;
        render::CharacterDrawSettings character_settings{settings_.light_scale, settings_.fullbright,
                                                         &materials_->params()};
        character_settings.visibility = settings_.visibility;
        character_settings.dynamic_lights = &frame_model_lights_;
        // Character shadows on the prop entities too (OpenBL's).
        const std::vector<render::MovingShadowReceiver> moving_receivers =
            props_ && !v.cubemap ? props_->moving_shadow_receivers() : std::vector<render::MovingShadowReceiver>{};
        character_settings.moving_receivers = &moving_receivers;
        character_settings.fog = fog;
        character_settings.eye = {eye.x, eye.y, eye.z};
        character_settings.envmaps = settings_.envmaps;
        character_settings.bumpmaps = settings_.bumpmaps;
        character_settings.skin = record_.skin;
        character_settings.wet = record_.wet_characters;
        // The opaque renderers, each recorded on a thread of its own, run in
        // this order. The shadows go on the world and the static props, under characters.
        record_parallel(cmd, {[&](rhi::CommandList& c) { world_->draw_opaque(c, m, settings_); },
                              [&](rhi::CommandList& c) {
                                  if (props_) {
                                      props_->draw_opaque(c, m, prop_settings);
                                  }
                              },
                              [&](rhi::CommandList& c) {
                                  if (characters_ && !v.cubemap) {
                                      characters_->draw_shadows(c, m, character_settings);
                                  }
                              },
                              [&](rhi::CommandList& c) {
                                  if (characters_ && !v.cubemap) {
                                      characters_->draw_opaque(c, m, character_settings);
                                  }
                              },
                              [&](rhi::CommandList& c) {
                                  if (ropes_) {
                                      ropes_->draw_opaque(c, m, {eye.x, eye.y, eye.z}, fog, false, record_.wind);
                                  }
                                  if (detail_props_) {
                                      detail_props_->draw(c, m, {eye.x, eye.y, eye.z}, fog, settings_.visibility,
                                                          record_.wind);
                                  }
                              }});
        // Ambient occlusion (OpenBL's; docs/RENDERING.md#ambient-occlusion):
        // from the depth so far, over what is opaque, under the rest. The
        // light shafts (OpenBL's; docs/RENDERING.md#light-shafts): the air
        // summed from it, added once the rest is drawn.
        const bool shafts = v.shafts && v.depth_target && v.depth_target->depth_texture();
        const bool soft = v.soft && v.depth_target && v.depth_target->depth_texture();
        if (v.depth_target && v.depth_target->depth_texture() && (v.occlusion || shafts || soft)) {
            cmd.end_render_target();
            if (v.occlusion) {
                if (!occlusion_) {
                    occlusion_ = std::make_unique<render::AmbientOcclusion>(device_);
                }
                occlusion_->prepare(cmd, *v.depth_target->depth_texture(), v.clip_projection, fog);
            }
            if (shafts) {
                if (!light_shafts_) {
                    light_shafts_ = std::make_unique<render::LightShafts>(device_);
                }
                light_shafts_->prepare(cmd, v.depth_target->texture(), *v.depth_target->depth_texture(), v.clip_projection,
                                       view, eye, shaft_draw_,
                                       fog);
            }
            cmd.resume_render_target(*v.depth_target);
            if (v.occlusion) {
                occlusion_->apply(cmd);
            }
        }
        // The beams shown now: added to what is behind, so drawn before the
        // translucent pass in any order (OpenBL's: the original sorts them
        // with the translucent entities).
        if (beams_ && !v.cubemap) {
            beams_->draw(cmd, m, {eye.x, eye.y, eye.z}, record_.beams, settings_.time);
        }
        // Breaking glass's shards: small and mostly beyond the glass, so
        // drawn before the translucent pass too (OpenBL's: the original sorts
        // them with the translucent entities).
        // Wet footprints (OpenBL's; docs/RENDERING.md#wet-footsteps).
        if (!v.cubemap && !record_.prints.empty()) {
            footstep_renderer().draw(cmd, m, fog, record_.prints);
        }
        if (shards_ && !v.cubemap) {
            shards_->draw(cmd, m, {eye.x, eye.y, eye.z}, fog, record_.shards);
        }
        // Realistic glass (OpenBL's; docs/RENDERING.md#realistic-glass).
        const bool glass = v.glass && v.depth_target && v.depth_target->depth_texture();
        if (glass) {
            glass_view_ = {};
            glass_view_.depth_terms = {v.clip_projection[2][2], v.clip_projection[3][2]};
            glass_view_.hits = &record_.glass_hits;
            settings_.glass = prop_settings.glass = &glass_view_;
        }
        draw_translucent(cmd, m, to_array(view), eye, fog, false, 1.0f, prop_settings,
                         v.cubemap ? nullptr : &character_settings, soft ? v.depth_target->depth_texture() : nullptr,
                         glass ? v.depth_target : nullptr);
        settings_.glass = nullptr;
        // Wet reflections and puddles (OpenBL's;
        // docs/RENDERING.md#wet-reflections): marched from all of the view
        // drawn so far (the lamps' glows and the signs in it), under the rain.
        // Polished floors too (floor reflections, OpenBL's;
        // docs/RENDERING.md#floor-reflections), wet or not.
        const bool wet_view = v.wet > 0.0f && record_.rain.grid;
        if ((wet_view || v.floors) && v.depth_target && v.depth_target->depth_texture()) {
            if (!wet_reflections_) {
                wet_reflections_ = std::make_unique<render::WetReflections>(device_);
            }
            render::WetReflections::Cover cover;
            if (wet_view) {
                const game::RainCover::Grid& g = *record_.rain.grid;
                cover = {g.corner, g.halves, g.surfaces, g.gloss};
            }
            cmd.end_render_target();
            const rhi::Texture* floors =
                v.floors ? world_->draw_floor_gloss(cmd, m, *v.depth_target->depth_texture(),
                                                    {v.clip_projection[2][2], v.clip_projection[3][2]})
                         : nullptr;
            wet_reflections_->prepare(cmd, v.depth_target->texture(), *v.depth_target->depth_texture(),
                                      v.clip_projection, view, eye, fog, cover,
                                      {wet_view ? v.wet : 0.0f, record_.rain.intensity, record_.rain.time,
                                       record_.wet_reflections, record_.puddles, record_.puddle_steps, floors});
            cmd.resume_render_target(*v.depth_target);
            wet_reflections_->apply(cmd);
        }
        if (!v.cubemap && !record_.splashes.empty()) {
            footstep_renderer().draw(cmd, m, fog, record_.splashes);
        }
        if (v.dust && !v.cubemap) {
            draw_dust(cmd, v, m, fog);
        }
        if (v.rain) {
            draw_rain(cmd, v, m, fog);
        }
        if (shafts && light_shafts_) {
            light_shafts_->apply(cmd);
        }
    }

    // Draws that share nothing they change, recorded on the job pool's
    // threads and run in the order given (rhi::CommandList::record_parallel).
    static void record_parallel(rhi::CommandList& cmd,
                                std::initializer_list<std::function<void(rhi::CommandList&)>> parts) {
        cmd.record_parallel(parts.size(), [&](std::size_t i, rhi::CommandList& c) { parts.begin()[i](c); });
    }

    // Water, then everything translucent in the original's order: back to
    // front through the BSP, world surfaces before the entities in each leaf
    // (render/translucent.hpp). settings_ must already be set for this view.
    void draw_translucent(rhi::CommandList& cmd, const std::array<float, 16>& m, const std::array<float, 16>& view,
                          const glm::vec3& eye, const render::Fog& fog, bool skybox, float world_scale,
                          const render::PropDrawSettings& prop_settings,
                          const render::CharacterDrawSettings* character_settings,
                          const rhi::Texture* depth = nullptr, // For soft particles; null: none.
                          const rhi::RenderTarget* glass = nullptr) { // What glass_view_ is copied from; null: none.
        enum Source : std::uint32_t { kWorld, kProps, kCharacters, kSprites, kParticles };
        world_->draw_water_surfaces(cmd, m, settings_);
        // The 3-D skybox has an order of its own, and the water's reflection
        // (whose eye is mirrored) its own pair: each is kept while its eye
        // stays put, so one shared by the real and mirrored eyes would be
        // made again in every view.
        formats::BspDrawOrder& draw_order = skybox ? (drawing_reflection_ ? reflection_sky_draw_order_ : sky_draw_order_)
                                                   : (drawing_reflection_ ? reflection_draw_order_ : draw_order_);
        draw_order.update({eye.x, eye.y, eye.z});
        translucent_.clear();
        world_->collect_translucent(draw_order, settings_, kWorld, translucent_);
        if (props_) {
            props_->collect_translucent(draw_order, prop_settings, kProps, translucent_);
        }
        if (characters_ && character_settings) {
            characters_->collect_translucent(draw_order, *character_settings, kCharacters, translucent_);
        }
        if (draw_sprites_) {
            sprites_->collect_translucent(draw_order, {eye.x, eye.y, eye.z}, skybox, kSprites, translucent_,
                                          settings_.visibility);
        }
        if (!drawing_cubemap_) {
            particles_->collect_translucent(draw_order, {eye.x, eye.y, eye.z}, skybox, kParticles, translucent_,
                                            settings_.visibility);
        }
        render::sort_back_to_front(translucent_);
        world_->begin_translucent(cmd, m, settings_);
        if (props_) {
            props_->begin_translucent(cmd, m, prop_settings);
        }
        if (characters_ && character_settings) {
            characters_->begin_translucent(m, *character_settings);
        }
        if (draw_sprites_) {
            sprites_->begin_translucent(cmd, m, view, {eye.x, eye.y, eye.z}, settings_.time, fog, skybox, world_scale);
        }
        // Camera axes in world space are the rows of the view rotation.
        particles_->begin_translucent(m, {view[0], view[4], view[8]}, {view[1], view[5], view[9]}, {eye.x, eye.y, eye.z},
                                      fog, depth);
        std::uint32_t last = UINT32_MAX;
        const auto copy_for_glass = [&] {
            if (!glass_scene_) {
                glass_scene_ = std::make_unique<render::GlassScene>(device_);
            }
            cmd.end_render_target();
            glass_scene_->copy(cmd, glass->texture(), *glass->depth_texture(), glass_view_);
            cmd.resume_render_target(*glass);
            last = UINT32_MAX;
        };
        // Broken glass's pieces, before the rest as the original's shards
        // are (the panes after them read the same copy).
        if (glass && std::any_of(record_.glass_debris.begin(), record_.glass_debris.end(),
                                 [&](const render::GlassDebrisDraw& d) { return render::glass_debris_in_view(d, m); })) {
            copy_for_glass();
            if (!debris_renderer_) {
                debris_renderer_ = std::make_unique<render::GlassDebrisRenderer>(device_, *materials_);
            }
            debris_renderer_->draw(cmd, m, {eye.x, eye.y, eye.z}, fog, glass_view_, record_.glass_debris);
        }
        for (const render::TranslucentItem& item : translucent_) {
            // The first pane of realistic glass: what is drawn so far is
            // copied for it and those after.
            if (glass && !glass_view_.scene &&
                ((item.source == kWorld && world_->glass_item(item.index)) ||
                 (item.source == kProps && props_->refract_item(item.index)))) {
                copy_for_glass();
            }
            const bool rebind = item.source != last;
            last = item.source;
            switch (item.source) {
            case kWorld:
                world_->draw_translucent_item(cmd, item.index, rebind);
                break;
            case kProps:
                props_->draw_translucent_item(cmd, item.index, rebind);
                break;
            case kCharacters:
                characters_->draw_translucent_item(cmd, item.index);
                break;
            case kSprites:
                sprites_->draw_translucent_item(cmd, item.index, rebind);
                break;
            case kParticles:
                particles_->draw_translucent_item(cmd, item.index);
                break;
            }
        }
    }

    // What record() draws with besides the renderers and settings_: this
    // frame's, kept by update(), so that record() reads nothing the next
    // frame's advance() changes while it runs on the render thread.
    struct FrameRecord {
        glm::mat4 projection{1.0f}, view{1.0f};
        glm::vec3 viewpoint{};
        float time = 0;
        std::optional<PanelRequest> panel;
        // The screen's overlays, and the bodies drawn refracting what is
        // behind them (Celerity, Obfuscate, Blood Shield, Fortitude).
        int trail = 0;
        float hidden = 0;
        float insight = 0; // Auspex's focus: game::InsightFocus::amount().
        bool shielded = false;
        int body_shielded = 0; // The player's body shows Blood Shield's highlight (1), or its brighter one, struck (2).
        std::vector<std::pair<std::int32_t, bool>> shielded_npcs; // NPC bodies under Blood Shield's highlight; struck.
        float body_cover = 0;          // Obfuscate's highlight over the player's body, how strongly.
        bool red = false;              // The frenzy's RedVision (red_vision()).
        bool view_model_cover = false; // And over the view model and its hands.
        std::vector<render::BeamDraw> beams; // env_beam's and the guns' tracers.
        std::vector<render::ShardDraw> shards; // Breaking glass's (update_glass).
        render::LodView lod; // The main camera's choice of the models' levels of detail.
        bool bloom = false;  // The options' Bloom (OpenBL's).
        bool occlusion = false; // The options' Ambient Occlusion (OpenBL's).
        bool shafts = false;    // The options' Light Shafts (OpenBL's).
        bool enhanced_water = false; // The options' Enhanced Water (OpenBL's).
        bool enhanced_rain = false;  // The options' Enhanced Rain (OpenBL's).
        bool tone_mapping = false;   // The options' Tone Mapping (OpenBL's).
        bool wet_reflections = false; // The options' Wet Reflections (OpenBL's).
        bool puddles = false;         // The options' Puddles (OpenBL's).
        bool lamp_shadows = false;    // The options' Lamp Shadows (OpenBL's).
        bool skin = false;            // The options' Skin and Eyes (OpenBL's).
        bool wet_characters = false;  // The options' Wet Characters (OpenBL's).
        bool floor_reflections = false; // The options' Floor reflections (OpenBL's).
        bool dust = false;              // The options' Dust in the light (OpenBL's).
        bool smooth_lighting = false; // The options' Smooth Lighting (OpenBL's).
        bool soft_particles = false;  // The options' Soft Particles (OpenBL's).
        bool glass = false;           // The options' Realistic Glass (OpenBL's).
        std::vector<render::GlassHit> glass_hits;
        std::vector<render::GlassDebrisDraw> glass_debris; // Its broken pieces (update_glass).
        float wet = 0;                // How wet the ground is, 0..1 (update_rain).
        // Wet footsteps' (update_footsteps): the prints, the splashes, and
        // the rings in the puddles (WetReflections::Settings::steps).
        std::vector<render::FootstepQuad> prints, splashes;
        std::vector<std::array<float, 4>> puddle_steps;
        // Enhanced rain's (update_rain).
        std::array<float, 3> wind{}; // The wind and the time (render/wind.hpp; OpenBL's); zero: none.
        struct Rain {
            float intensity = 0, flash = 0, time = 0;
            glm::vec3 velocity{0.0f}; // The camera's.
            std::array<float, 2> wind{};
            std::array<float, 2> drift{}; // render::RainFrame::drift.
            std::shared_ptr<const game::RainCover::Grid> grid;
        } rain;
        // Bach's holy light blinds the player: its rays as they stand, drawn
        // with the holylight sky box in place of the map.
        std::optional<std::vector<game::GodLightRay>> holy_light;
    };
    FrameRecord record_;
    game::GodLightRays god_rays_; // Kept from blind to blind, as the original's static one.
    float holy_clock_ = -1.0f;
    std::unique_ptr<render::GodLightRenderer> god_light_;
    std::unique_ptr<render::SkyRenderer> holy_sky_;
    bool holy_sky_missing_ = false;
    float frame_time_ = 0; // The world's clock this frame (advance()'s, for update()).
    std::vector<std::pair<sim::EntityId, std::map<std::string, float>>> pending_faces_; // set_face()'s.
    // The options (set_options), for update() to hand the renderers.
    std::optional<game::Settings> options_;
    bool drawn_combat_effects_ = true;
    render::WorldDrawSettings settings_;
    // What the view being drawn can see (null with --no-cull), and what the
    // main camera sees (for animating characters).
    std::unique_ptr<formats::ViewVisibility> visibility_, main_visibility_;
    std::vector<std::unique_ptr<formats::ViewVisibility>> monitor_visibility_; // Each monitor's camera's.
    std::vector<const formats::ViewVisibility*> monitor_seen_;
    const formats::ViewVisibility* view_visibility(const formats::Vec3& eye, const std::array<float, 16>& m) {
        if (!visibility_) {
            return nullptr;
        }
        visibility_->update(eye, m);
        return visibility_.get();
    }
    rhi::Device& device_;
    std::unique_ptr<render::ScreenFeedback> feedback_; // Celerity's motion blur, Obfuscate's overlay.
    // Bloom (OpenBL's; docs/RENDERING.md#bloom): made when first drawn.
    std::unique_ptr<render::Bloom> bloom_;
    std::unique_ptr<render::AmbientOcclusion> occlusion_; // Likewise (docs/RENDERING.md#ambient-occlusion).
    std::unique_ptr<render::WetReflections> wet_reflections_; // docs/RENDERING.md#wet-reflections.
    // Lamp shadows (OpenBL's; docs/RENDERING.md#lamp-shadows): which lamps
    // cast, each fading in and out, and their depth maps.
    std::unique_ptr<render::LampShadows> lamp_shadows_;
    struct ShadowLamp {
        std::size_t light = 0; // Its index in BspFile::world_lights.
        float weight = 0.0f;
        bool wanted = false;
        float score = 0.0f;
    };
    std::vector<ShadowLamp> shadow_lamps_;
    float shadow_lamp_clock_ = -1.0f;
    static constexpr float kShadowLampFade = 0.5f;  // Seconds to fade in or out.
    static constexpr float kShadowLampMin = 0.12f;  // Lightmap units at the eye a lamp must bring.
    // The lamps casting shadows from `eye`: the point and spot lights (the
    // maps' lamps and the lights hung by them) that bring the most light
    // where the player is, in its PVS, at most LampShadows::kMaps; one
    // dropped fades out while a slot is free.
    std::vector<render::LampShadows::Lamp> pick_shadow_lamps(const glm::vec3& eye, float time) {
        const formats::ViewVisibility* seen = settings_.visibility;
        const std::span<const float> styles =
            settings_.style_values ? std::span<const float>(*settings_.style_values) : std::span<const float>{};
        const auto style_of = [&](const formats::BspWorldLight& w) {
            return w.style >= 0 && static_cast<std::size_t>(w.style) < styles.size()
                       ? styles[static_cast<std::size_t>(w.style)]
                       : 1.0f;
        };
        // What each brings at the eye, as the lightmaps reckon it (no cone, no n.l).
        std::vector<std::pair<float, std::size_t>> scored;
        for (std::size_t i = 0; i < bsp_.world_lights.size(); ++i) {
            const formats::BspWorldLight& w = bsp_.world_lights[i];
            if (w.type != formats::BspLightType::Point && w.type != formats::BspLightType::Spot) {
                continue;
            }
            const float dx = w.origin[0] - eye.x, dy = w.origin[1] - eye.y, dz = w.origin[2] - eye.z;
            const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (d > render::LampShadows::reach(w) || (seen && !seen->cluster(w.cluster))) {
                continue;
            }
            const float lum = 0.3f * w.intensity[0] + 0.59f * w.intensity[1] + 0.11f * w.intensity[2];
            const float e = lum * style_of(w) /
                            std::max(w.constant_attn + w.linear_attn * d + w.quadratic_attn * d * d, 1.0f);
            if (e >= kShadowLampMin) {
                scored.emplace_back(e, i);
            }
        }
        std::sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
        if (scored.size() > render::LampShadows::kMaps) {
            scored.resize(render::LampShadows::kMaps);
        }
        for (ShadowLamp& l : shadow_lamps_) {
            l.wanted = false;
        }
        for (const auto& [e, i] : scored) {
            auto it = std::find_if(shadow_lamps_.begin(), shadow_lamps_.end(),
                                   [&](const ShadowLamp& l) { return l.light == i; });
            if (it == shadow_lamps_.end()) {
                // A fresh start (the first frame, a jump) shows the lamps at once.
                shadow_lamps_.push_back({i, shadow_lamp_clock_ < 0.0f ? 1.0f : 0.0f, true, e});
            } else {
                it->wanted = true;
                it->score = e;
            }
        }
        const float step = shadow_lamp_clock_ >= 0.0f ? std::clamp(time - shadow_lamp_clock_, 0.0f, 0.25f) / kShadowLampFade
                                                      : 1.0f;
        shadow_lamp_clock_ = time;
        for (ShadowLamp& l : shadow_lamps_) {
            l.weight = std::clamp(l.weight + (l.wanted ? step : -step), 0.0f, 1.0f);
        }
        std::erase_if(shadow_lamps_, [](const ShadowLamp& l) { return !l.wanted && l.weight <= 0.0f; });
        // The wanted first, strongest first; those fading out as slots allow.
        std::stable_sort(shadow_lamps_.begin(), shadow_lamps_.end(), [](const ShadowLamp& a, const ShadowLamp& b) {
            return a.wanted != b.wanted ? a.wanted : a.score > b.score;
        });
        if (shadow_lamps_.size() > render::LampShadows::kMaps) {
            shadow_lamps_.resize(render::LampShadows::kMaps);
        }
        std::vector<render::LampShadows::Lamp> out;
        for (const ShadowLamp& l : shadow_lamps_) {
            const formats::BspWorldLight& w = bsp_.world_lights[l.light];
            out.push_back({&w, style_of(w), l.weight});
        }
        return out;
    }
    std::unique_ptr<render::LightShafts> light_shafts_;  // Likewise (docs/RENDERING.md#light-shafts).
    game::ShaftLights shaft_lights_;                       // Which lamps send rays (the render thread's).
    std::vector<render::LightShafts::Light> shaft_draw_;   // And as drawn this frame.
    float shaft_clock_ = -1.0f;
    // Enhanced water's glinting lamps (OpenBL's; the render thread's).
    static constexpr float kWaterLampHeight = 1200.0f; // Lamps up to this far above the water.
    static constexpr float kWaterLampReach = 1500.0f;  // Water this far from a lamp shows none of it.
    game::ShaftLights water_lamp_picks_;
    std::vector<render::WaterLamp> water_lamps_;
    float water_lamp_clock_ = -1.0f;
    // Enhanced rain (OpenBL's; docs/RENDERING.md#enhanced-rain). The
    // update's: where rain stops (its worker traces a copy of the world's
    // collision, made once the map has rain), the camera's motion, the
    // lightning's glow sprites. The render thread's: the renderer and the
    // lamps lighting the rain.
    std::unique_ptr<sim::Collision> rain_collision_;
    std::unique_ptr<game::RainCover> rain_cover_;
    game::RainCover::Grid rain_grid_;
    std::shared_ptr<const game::RainCover::Grid> rain_grid_shared_;
    glm::vec3 rain_eye_{0.0f}, rain_velocity_{0.0f};
    float rain_clock_ = -1.0f;
    std::optional<std::vector<sim::EntityId>> lightning_;
    bool lightning_lit_ = false;
    float lightning_since_ = -1.0f;
    std::unique_ptr<render::RainRenderer> rain_;
    static constexpr float kRainLampReach = 900.0f; // Rain this far from a lamp shows none of it.
    game::ShaftLights rain_lamp_picks_;
    game::ShaftLights dust_lamp_picks_; // Dust in the light's (draw_dust).
    float dust_clock_ = -1.0f;
    std::vector<std::int8_t> lamp_indoors_; // Each world light's: 1 indoors, 0 not, -1 not known yet.
    float rain_lamp_clock_ = -1.0f;
    render::RainRenderer& rain_renderer() {
        if (!rain_) {
            rain_ = std::make_unique<render::RainRenderer>(device_);
        }
        return *rain_;
    }
public:
    // The wet footsteps so far, for a capture's report (empty: none).
    std::string footsteps_report() const override {
        const auto& l = player_landings_;
        if (!options_ || !options_->wet_footsteps) {
            return {};
        }
        const sim::Player* player = simulation_ ? simulation_->player() : nullptr;
        return "wet footsteps: the player's " + std::to_string(l[0]) + " unknown, " + std::to_string(l[1]) + " dry, " +
               std::to_string(l[2]) + " wet, " + std::to_string(l[3]) + " in puddles, " + std::to_string(l[4]) +
               " in water, feet " + std::to_string(player ? footsteps_.soak(static_cast<std::uint32_t>(player->id())) : 0.0f) +
               " wet; " + std::to_string(footsteps_.prints().size()) + " prints";
    }

private:
    // Whether enhanced rain stands in for an env_particle's: one that
    // follows the player (attach type 11), with the option on.
    bool rain_replaced(const sim::EnvParticle& e) const {
        return options_ && options_->enhanced_rain && e.attach_type() == 11;
    }
    // How strongly lightning lights the sky `since` seconds after it
    // struck: two flickers, then fading (OpenBL's).
    static float lightning_flash(float since) {
        if (since < 0.0f) {
            return 0.0f;
        }
        if (since < 0.06f) {
            return 1.0f;
        }
        if (since < 0.11f) {
            return 0.3f;
        }
        if (since < 0.18f) {
            return 0.85f;
        }
        return 0.85f * std::exp(-(since - 0.18f) * 7.0f);
    }
    // How glossy each of the map's surfaces (by texinfo) gets wet, for the
    // wet reflections (OpenBL's; docs/RENDERING.md#wet-reflections): by its
    // material's $surfaceprop, read once a texture (texdata). Water and
    // slime: none (they have their own); grass, dirt, sand, gravel, mud,
    // foliage, carpet and cloth: little; wood: some; the rest (concrete,
    // asphalt, tile, brick, rock, metal, glass): fully.
    std::shared_ptr<const std::vector<float>> wet_gloss_table() const {
        auto table = std::make_shared<std::vector<float>>(bsp_.texinfos.size(), 1.0f);
        std::unordered_map<std::int32_t, float> by_texdata;
        for (std::size_t i = 0; i < bsp_.texinfos.size(); ++i) {
            const std::int32_t data = bsp_.texinfos[i].texdata;
            auto it = by_texdata.find(data);
            if (it == by_texdata.end()) {
                std::string name = simulation_->surface(static_cast<std::int32_t>(i)).name;
                std::transform(name.begin(), name.end(), name.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const auto has = [&](std::initializer_list<std::string_view> words) {
                    return std::any_of(words.begin(), words.end(),
                                       [&](std::string_view w) { return name.find(w) != std::string::npos; });
                };
                float g = 1.0f;
                if (has({"water", "slime", "wade"})) {
                    g = 0.0f;
                } else if (has({"grass", "dirt", "sand", "gravel", "mud", "foliage", "carpet", "cloth", "fabric",
                                "snow", "flesh", "paper", "cardboard"})) {
                    g = 0.15f;
                } else if (has({"wood"})) {
                    g = 0.5f;
                }
                it = by_texdata.emplace(data, g).first;
            }
            (*table)[i] = it->second;
        }
        return table;
    }
    std::shared_ptr<const std::vector<float>> wet_gloss_;
    const std::shared_ptr<const std::vector<float>>& wet_gloss() {
        if (!wet_gloss_) {
            wet_gloss_ = wet_gloss_table();
        }
        return wet_gloss_;
    }
    // Wet footprints and splashes (OpenBL's; docs/RENDERING.md#wet-footsteps):
    // the player's steps as they are heard, those of the people near the
    // eye by the way they go.
    game::WetFootsteps footsteps_;
    float footstep_clock_ = -1.0f;
    std::array<int, 5> player_landings_{}; // By game::WetFootsteps::Landed, for the report.
    float ground_wet_ = 0.0f; // How wet the ground is, 0..1 (update_rain).
    float rain_falling_ = 0.0f; // How hard the rain falls, 0..1 (update_rain).
    std::optional<std::uint32_t> player_steps_;
    std::unique_ptr<render::FootstepRenderer> footstep_renderer_;
    static constexpr float kFootstepReach = 900.0f; // People further from the eye leave none.
    render::FootstepRenderer& footstep_renderer() {
        if (!footstep_renderer_) {
            footstep_renderer_ = std::make_unique<render::FootstepRenderer>(device_);
        }
        return *footstep_renderer_;
    }
    std::optional<game::WetFootsteps::Ground> ground_underfoot(const formats::Vec3& at, sim::EntityId walker) {
        // From the knees: the water's surface, ankle-deep and more, is above the feet.
        const sim::Trace t = simulation_->trace({at[0], at[1], at[2] + 34.0f}, {at[0], at[1], at[2] - 24.0f}, {0, 0, 0},
                                                {0, 0, 0}, sim::contents::Solid | sim::contents::Window |
                                                               sim::contents::Grate | sim::contents::Water |
                                                               sim::contents::Moveable, walker);
        if (t.start_solid || t.fraction >= 1.0f || t.normal[2] < 0.7f) {
            return std::nullopt;
        }
        game::WetFootsteps::Ground g;
        g.point = t.end;
        g.normal = t.normal;
        if ((t.contents & sim::contents::Water) != 0) {
            g.water = true;
            return g;
        }
        const std::vector<float>& table = *wet_gloss();
        const bool known = t.texinfo >= 0 && static_cast<std::size_t>(t.texinfo) < table.size();
        const float gloss = known ? table[static_cast<std::size_t>(t.texinfo)] : 0.7f;
        // Prints: on the map's own hard floors (not what may move away).
        g.takes_prints = known && t.entity < 0 && gloss >= 0.4f;
        if (ground_wet_ > 0.0f && rain_cover_) {
            const std::optional<float> floor = rain_cover_->floor_at(t.end[0], t.end[1]);
            if (!floor) {
                return std::nullopt; // Not known yet whether it rains here.
            }
            if (*floor < game::RainCover::kNone && std::abs(*floor - t.end[2]) < 14.0f &&
                rain_cover_->surface_at(t.end[0], t.end[1]).value_or(false)) {
                g.wet = ground_wet_;
                if (record_.puddles && gloss > 0.6f && t.normal[2] > 0.96f) {
                    g.puddle = game::puddle_at(t.end[0], t.end[1], ground_wet_);
                }
            }
        }
        return g;
    }
    void update_footsteps(const glm::vec3& eye, float time) {
        record_.prints.clear();
        record_.splashes.clear();
        record_.puddle_steps.clear();
        if (!simulation_ || !options_ || !options_->wet_footsteps) {
            footstep_clock_ = -1.0f;
            player_steps_.reset();
            footsteps_.clear();
            return;
        }
        const Profile::Scope profile("draw: footsteps");
        const float dt = footstep_clock_ >= 0.0f ? std::clamp(time - footstep_clock_, 0.0f, 0.25f) : 0.0f;
        footstep_clock_ = time;
        footsteps_.update(dt);
        sim::EntityId walker = sim::kNoEntity;
        game::WetFootsteps::World world;
        world.ground = [&](const formats::Vec3& at) { return ground_underfoot(at, walker); };
        world.light = [&](const formats::Vec3& at) {
            return std::pow(std::clamp(sim::light_at(*simulation_, at, frame_styles_), 0.0f, 1.0f), 1.0f / 2.2f);
        };
        const sim::Player* player = simulation_->player();
        if (player) {
            const std::uint32_t steps = player->steps_taken();
            if (player_steps_ && *player_steps_ != steps && (player->on_ground() || player->water_level() > 0) &&
                player->water_level() < 3) {
                walker = player->id();
                const formats::Vec3 v = player->velocity();
                const float speed = std::sqrt(v[0] * v[0] + v[1] * v[1]);
                const float force = std::clamp(speed / 220.0f, 0.3f, 1.0f);
                const auto landed = footsteps_.step(static_cast<std::uint32_t>(walker), player->feet(), player->body_yaw(),
                                                    player->stepped_left(), force, world);
                ++player_landings_[static_cast<std::size_t>(landed)];
                // In a puddle the step sounds of water too (in water it
                // already does), for the ear alone: no one hears more of it.
                if (landed == game::WetFootsteps::Landed::Puddle) {
                    const formats::SurfaceProperty& water = simulation_->surface_properties().find("water");
                    sim::Sound s;
                    s.path = simulation_->pick_sound(water.all(player->stepped_left() ? "stepleft" : "stepright"));
                    if (!s.path.empty()) {
                        s.source = walker;
                        s.volume = 0.3f * force * (player->crouched() ? 0.5f : 1.0f);
                        s.soundlevel = 75;
                        simulation_->start_sound(std::move(s));
                    }
                }
            }
            player_steps_ = steps;
        }
        for (const sim::EntityId id : simulation_->ids_of<sim::Npc>()) {
            const sim::Entity* e = simulation_->entity(id);
            if (!e || e->removed() || e->hidden() || (player && id == player->id()) ||
                formats::iequals(e->classname(), "npc_VRat") || formats::iequals(e->classname(), "npc_VScurrying")) {
                continue;
            }
            const formats::Vec3 at = e->position();
            const float dx = at[0] - eye.x, dy = at[1] - eye.y, dz = at[2] - eye.z;
            if (dx * dx + dy * dy + dz * dz > kFootstepReach * kFootstepReach) {
                continue;
            }
            const sim::Character* c = simulation_->character(id);
            if (!c || sim::dead(*c)) {
                continue;
            }
            walker = id;
            footsteps_.walk(static_cast<std::uint32_t>(id), at, dt, world);
        }
        // What is drawn of them: each lifted off its ground a little, more
        // of it further away, where the depth is coarser.
        const auto lift = [&](const formats::Vec3& p) {
            return 0.12f + 0.0012f * glm::length(glm::vec3(p[0], p[1], p[2]) - eye);
        };
        for (const game::WetFootsteps::Print& p : footsteps_.prints()) {
            const glm::vec3 n(p.normal[0], p.normal[1], p.normal[2]), f(p.forward[0], p.forward[1], p.forward[2]);
            const glm::vec3 r = glm::cross(f, n) * (p.left ? -1.0f : 1.0f) * game::WetFootsteps::kFootHalfWidth;
            const glm::vec3 u = f * game::WetFootsteps::kFootHalfLength;
            const glm::vec3 c = glm::vec3(p.point[0], p.point[1], p.point[2]) + n * lift(p.point);
            record_.prints.push_back({{c.x, c.y, c.z}, {r.x, r.y, r.z}, {u.x, u.y, u.z}, {0, 0, 0, 0.8f * std::pow(p.shown(), 0.6f)},
                                      render::FootstepQuad::Shape::Print});
        }
        for (const game::WetFootsteps::Ring& r : footsteps_.rings()) {
            const float t = r.age / game::WetFootsteps::kRingSeconds;
            if (r.puddle) {
                record_.puddle_steps.push_back({r.point[0], r.point[1], r.age, r.strength});
            }
            const float radius = (4.0f + 26.0f * t) * (0.6f + 0.4f * r.strength);
            const float shade = 0.2f + 0.65f * r.light;
            record_.splashes.push_back({{r.point[0], r.point[1], r.point[2] + lift(r.point)}, {radius, 0, 0},
                                        {0, radius, 0}, {shade * 0.92f, shade * 0.97f, shade, 0.5f * r.strength * (1.0f - t) * (1.0f - t)},
                                        render::FootstepQuad::Shape::Ring});
        }
        for (const game::WetFootsteps::Drop& d : footsteps_.drops()) {
            // A streak along its way, facing the eye.
            const glm::vec3 p(d.position[0], d.position[1], d.position[2]), v(d.velocity[0], d.velocity[1], d.velocity[2]);
            const float speed = glm::length(v);
            const glm::vec3 along = speed > 1.0f ? v / speed : glm::vec3(0, 0, 1);
            glm::vec3 across = glm::cross(along, eye - p);
            const float w = glm::length(across);
            across = w > 1e-3f ? across / w : glm::vec3(1, 0, 0);
            const glm::vec3 u = along * (d.size + speed * 0.008f), r = across * d.size;
            const float shade = 0.2f + 0.7f * d.light;
            record_.splashes.push_back({{p.x, p.y, p.z}, {r.x, r.y, r.z}, {u.x, u.y, u.z},
                                        {shade * 0.94f, shade * 0.98f, shade, 0.6f}, render::FootstepQuad::Shape::Drop});
        }
    }
    // Enhanced rain's frame (OpenBL's; docs/RENDERING.md#enhanced-rain),
    // from the player's eye `eye`: how much falls (the strongest rate of
    // the env_particles it stands in for), where it stops, the camera's
    // motion, the wind, and lightning (the maps' glow sprites, on for the
    // strike's 0.35 s).
    // OpenBL's wet characters (docs/RENDERING.md#wet-characters): the rain
    // falling on each character's head, if nothing above it stops the rain
    // first (the rain cover's column there).
    void update_wet_characters(float time) {
        if (!characters_ || !record_.wet_characters) {
            return;
        }
        characters_->update_wetness(time, [this](const std::array<float, 3>& top) -> std::optional<float> {
            if (rain_falling_ <= 0.0f) {
                return 0.0f;
            }
            if (!rain_cover_) {
                return std::nullopt;
            }
            const std::optional<float> floor = rain_cover_->floor_at(top[0], top[1]);
            if (!floor) {
                return std::nullopt; // Not known yet.
            }
            return *floor < game::RainCover::kNone && *floor <= top[2] + 4.0f ? rain_falling_ : 0.0f;
        });
    }
    void update_rain(const glm::vec3& eye, float time) {
        record_.rain = {};
        record_.wet = 0.0f;
        record_.wind = {};
        rain_falling_ = 0.0f;
        if (!simulation_) {
            rain_clock_ = -1.0f;
            return;
        }
        float intensity = 0.0f;
        for (const sim::EntityId id : simulation_->ids_of<sim::EnvParticle>()) {
            const auto* e = static_cast<const sim::EnvParticle*>(simulation_->entity(id));
            if (e && !e->removed() && !e->hidden() && e->on() && e->attach_type() == 11) {
                intensity = std::max(intensity, e->rate_scale_at(simulation_->time()));
            }
        }
        rain_falling_ = std::clamp(intensity, 0.0f, 1.0f);
        if (options_ && options_->wind) {
            const std::array<float, 2> w = render::wind_at(time, intensity);
            record_.wind = {w[0], w[1], time};
        }
        ground_wet_ = 0.0f;
        const bool wet_footsteps = options_ && options_->wet_footsteps;
        const bool wet_characters = record_.wet_characters;
        if (!(record_.enhanced_rain || record_.wet_reflections || record_.puddles || wet_footsteps || wet_characters)) {
            rain_clock_ = -1.0f;
            return;
        }
        if (!lightning_) {
            lightning_.emplace();
            for (const sim::EntityId id : simulation_->find_by_class("env_sprite")) {
                const sim::Entity* e = simulation_->entity(id);
                std::string model(e->value("model"));
                std::transform(model.begin(), model.end(), model.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                if (model.find("lightningglow") != std::string::npos) {
                    lightning_->push_back(id);
                }
            }
        }
        bool lit = false;
        for (const sim::EntityId id : *lightning_) {
            const sim::Entity* e = simulation_->entity(id);
            lit = lit || (e && !e->removed() && !e->hidden());
        }
        if (lit && !lightning_lit_) {
            lightning_since_ = time;
        }
        lightning_lit_ = lit;
        record_.rain.flash = lightning_since_ >= 0.0f && (!options_ || options_->sky_flashes) ? lightning_flash(time - lightning_since_) : 0.0f;
        // The ground's wetness (wet reflections, OpenBL's): the world's
        // (FadeGlobalWetness), or as strong as the rain falling (the maps
        // that rain from the start leave it dry).
        const float wet = record_.wet_reflections || record_.puddles || wet_footsteps
                              ? std::clamp(std::max(simulation_->wetness(), intensity), 0.0f, 1.0f)
                              : 0.0f;
        if (((record_.enhanced_rain || wet_characters) && intensity > 0.0f) || wet > 0.0f) {
            if (!rain_cover_) {
                rain_collision_ = std::make_unique<sim::Collision>(simulation_->collision());
                const sim::Collision* c = rain_collision_.get();
                const formats::BspFile* bsp = &bsp_;
                game::RainCover::World w;
                w.outdoors = [bsp](const std::array<float, 3>& p) {
                    return bsp->leafs.empty() || (bsp->leafs[bsp->leaf_at({p[0], p[1], p[2]})].contents & 0x800) != 0;
                };
                w.open_sky = [c, bsp](const std::array<float, 3>& p) {
                    const sim::Trace t = c->trace(0, {p[0], p[1], p[2]}, {p[0], p[1], p[2] + 16384.0f}, {0, 0, 0},
                                                  {0, 0, 0}, sim::contents::Solid | sim::contents::Window |
                                                                 sim::contents::Grate | sim::contents::Moveable);
                    if (t.start_solid) {
                        return false;
                    }
                    if (t.fraction >= 1.0f) {
                        return true;
                    }
                    return t.texinfo >= 0 && static_cast<std::size_t>(t.texinfo) < bsp->texinfos.size() &&
                           (bsp->texinfos[static_cast<std::size_t>(t.texinfo)].flags &
                            (formats::surf_flags::Sky | formats::surf_flags::Sky2D)) != 0;
                };
                std::shared_ptr<const std::vector<float>> gloss = wet_gloss();
                // What the rain falls on below (x, y, top), and whether that is
                // a prop's hull (a static prop's: no texinfo).
                const auto cast = [c, gloss](float x, float y, float top, float bottom, bool& prop) -> game::RainCover::Hit {
                    const sim::Trace t = c->trace(0, {x, y, top}, {x, y, bottom}, {0, 0, 0}, {0, 0, 0},
                                                  sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                                      sim::contents::Water | sim::contents::Moveable);
                    prop = false;
                    if (t.start_solid) {
                        return top;
                    }
                    const bool water = (t.contents & sim::contents::Water) != 0;
                    const bool hull = t.texinfo < 0 || static_cast<std::size_t>(t.texinfo) >= gloss->size();
                    prop = t.fraction < 1.0f && !water && hull;
                    // Water mirrors on its own (Enhanced Water); a prop's
                    // hull as painted metal or plastic.
                    const float g = water ? 0.0f : hull ? 0.7f : (*gloss)[static_cast<std::size_t>(t.texinfo)];
                    return {t.end[2], g};
                };
                w.floor = [cast](const std::array<float, 3>& from, float bottom) -> game::RainCover::Hit {
                    bool prop = false;
                    const game::RainCover::Hit h = cast(from[0], from[1], from[2], bottom, prop);
                    if (!prop) {
                        return h;
                    }
                    // OpenBL's: a thin prop (a lamp post, a hydrant, a sign, a
                    // railing) shelters nothing, rain falling all round it.
                    // Where the ground kThin to both sides of the column, on
                    // either axis, is reached well below the hull, the column
                    // takes that ground (the higher side's: a post at the kerb
                    // stands on the pavement). A car or an awning, wider, still
                    // keeps the ground under it dry.
                    constexpr float kThin = 32.0f;
                    constexpr float kBelowHull = 24.0f;
                    for (const auto& [dx, dy] : {std::pair{kThin, 0.0f}, std::pair{0.0f, kThin}}) {
                        bool prop_a = false, prop_b = false;
                        const game::RainCover::Hit a = cast(from[0] + dx, from[1] + dy, from[2], bottom, prop_a);
                        const game::RainCover::Hit b = cast(from[0] - dx, from[1] - dy, from[2], bottom, prop_b);
                        if (!prop_a && !prop_b && a.z < h.z - kBelowHull && b.z < h.z - kBelowHull) {
                            return a.z >= b.z ? a : b;
                        }
                    }
                    return h;
                };
                rain_cover_ = std::make_unique<game::RainCover>(std::move(w));
            }
            rain_cover_->follow({eye.x, eye.y, eye.z});
            if (rain_cover_->take(rain_grid_)) {
                rain_grid_shared_ = std::make_shared<const game::RainCover::Grid>(rain_grid_);
            }
        }
        // The camera's motion, for the streaks (a jump, as a teleport, is none).
        if (rain_clock_ >= 0.0f && time > rain_clock_) {
            glm::vec3 v = (eye - rain_eye_) / (time - rain_clock_);
            if (glm::length(v) > 1500.0f) {
                v = glm::vec3(0.0f);
            }
            rain_velocity_ = glm::mix(rain_velocity_, v, 0.35f);
        }
        rain_eye_ = eye;
        rain_clock_ = time;
        record_.rain.intensity = intensity;
        record_.wet = record_.wet_reflections || record_.puddles ? wet : 0.0f;
        ground_wet_ = wet;
        record_.rain.time = time;
        record_.rain.velocity = rain_velocity_;
        // A light wind, gusting slowly (OpenBL's): 45 + 30 sin(0.13 t)
        // across x, 25 + 20 sin(0.07 t + 1) across y; and how far it has
        // carried the rain since the hour, its integral.
        record_.rain.wind = {45.0f + 30.0f * std::sin(time * 0.13f), 25.0f + 20.0f * std::sin(time * 0.07f + 1.0f)};
        {
            const auto carried = [](double t) {
                return std::array<double, 2>{45.0 * t - 30.0 / 0.13 * std::cos(0.13 * t),
                                             25.0 * t - 20.0 / 0.07 * std::cos(0.07 * t + 1.0)};
            };
            const double now = time, hour = 3600.0 * std::floor(now / 3600.0);
            const auto a = carried(now), b = carried(hour);
            record_.rain.drift = {static_cast<float>(a[0] - b[0]), static_cast<float>(a[1] - b[1])};
        }
        record_.rain.grid = rain_grid_shared_;
    }
    // Enhanced rain over view `v` (OpenBL's): lit by the lamps near the eye
    // in its PVS, as game::ShaftLights picks and fades them.
    void draw_rain(rhi::CommandList& cmd, const View& v, const std::array<float, 16>& m, const render::Fog& fog) {
        const FrameRecord::Rain& r = record_.rain;
        const glm::vec3& eye = v.eye;
        const formats::ViewVisibility* seen = settings_.visibility;
        const auto near = [&](const formats::BspWorldLight& l) {
            const float dx = l.origin[0] - eye.x, dy = l.origin[1] - eye.y, dz = l.origin[2] - eye.z;
            return dx * dx + dy * dy + dz * dz < (kRainLampReach + 400.0f) * (kRainLampReach + 400.0f) &&
                   (!seen || seen->cluster(l.cluster));
        };
        const std::span<const float> styles =
            settings_.style_values ? std::span<const float>(*settings_.style_values) : std::span<const float>{};
        rain_lamp_picks_.update(bsp_.world_lights, {eye.x, eye.y, eye.z}, styles, near,
                                rain_lamp_clock_ >= 0.0f ? std::clamp(r.time - rain_lamp_clock_, 0.0f, 0.25f) : 0.0f);
        rain_lamp_clock_ = r.time;
        render::RainFrame f;
        f.intensity = r.intensity;
        f.flash = r.flash;
        f.time = r.time;
        f.camera_velocity = {r.velocity.x, r.velocity.y, r.velocity.z};
        f.wind = r.wind;
        f.drift = r.drift;
        for (const game::ShaftLight& s : rain_lamp_picks_.lights()) {
            const formats::BspWorldLight& w = bsp_.world_lights[s.light];
            const float brightest = std::max({w.intensity[0], w.intensity[1], w.intensity[2], 1e-6f});
            const float k = game::shaft_strength(w.intensity) / brightest * s.weight;
            f.lights.push_back({{s.origin[0], s.origin[1], s.origin[2]},
                                kRainLampReach,
                                {w.intensity[0] * k, w.intensity[1] * k, w.intensity[2] * k}});
        }
        f.corner = r.grid->corner;
        f.halves = r.grid->halves;
        f.surfaces = r.grid->surfaces;
        const float pixel_scale = 2.0f / (std::abs(v.clip_projection[1][1]) * static_cast<float>(device_.frame_height()));
        rain_renderer().draw(cmd, m, {eye.x, eye.y, eye.z}, pixel_scale, fog, f);
    }
    // Dust in the light (OpenBL's; docs/RENDERING.md#dust-in-the-light)
    // over view `v`: motes in the light of the lamps indoors near the eye
    // in its PVS, as game::ShaftLights picks and fades them. A lamp is
    // indoors when straight above it the world has a ceiling before any sky.
    void draw_dust(rhi::CommandList& cmd, const View& v, const std::array<float, 16>& m, const render::Fog& fog) {
        const glm::vec3& eye = v.eye;
        if (lamp_indoors_.size() != bsp_.world_lights.size()) {
            lamp_indoors_.assign(bsp_.world_lights.size(), -1);
        }
        const formats::ViewVisibility* seen = settings_.visibility;
        const auto near = [&](const formats::BspWorldLight& l) {
            const float dx = l.origin[0] - eye.x, dy = l.origin[1] - eye.y, dz = l.origin[2] - eye.z;
            constexpr float kReach = game::kDustSeen + game::kDustSpotReach;
            if (dx * dx + dy * dy + dz * dz > kReach * kReach || (seen && !seen->cluster(l.cluster))) {
                return false;
            }
            std::int8_t& indoors = lamp_indoors_[static_cast<std::size_t>(&l - bsp_.world_lights.data())];
            if (indoors < 0) {
                bool sky = false;
                const auto ceiling = bsp_.trace_lightmap(l.origin, {l.origin[0], l.origin[1], l.origin[2] + 4096.0f}, &sky);
                indoors = ceiling && !sky ? 1 : 0;
            }
            return indoors == 1;
        };
        const std::span<const float> styles =
            settings_.style_values ? std::span<const float>(*settings_.style_values) : std::span<const float>{};
        const float time = record_.time;
        dust_lamp_picks_.update(bsp_.world_lights, {eye.x, eye.y, eye.z}, styles, near,
                                dust_clock_ >= 0.0f ? std::clamp(time - dust_clock_, 0.0f, 0.25f) : 0.0f);
        dust_clock_ = time;
        std::vector<game::DustMote> motes;
        for (const game::ShaftLight& s : dust_lamp_picks_.lights()) {
            game::DustLamp lamp;
            lamp.origin = s.origin;
            const formats::BspWorldLight& w = bsp_.world_lights[s.light];
            const float brightest = std::max({w.intensity[0], w.intensity[1], w.intensity[2], 1e-6f});
            lamp.color = {w.intensity[0] / brightest, w.intensity[1] / brightest, w.intensity[2] / brightest};
            lamp.weight = s.weight * game::shaft_strength(w.intensity);
            lamp.spot = s.spot;
            lamp.direction = s.direction;
            lamp.cos_outer = s.cos_outer;
            lamp.seed = static_cast<std::uint32_t>(s.light);
            game::dust_motes(lamp, time, {eye.x, eye.y, eye.z}, motes);
        }
        if (motes.empty()) {
            return;
        }
        std::vector<render::FootstepQuad> quads;
        quads.reserve(motes.size());
        for (const game::DustMote& d : motes) {
            quads.push_back({d.at, d.right, d.up, {d.color[0], d.color[1], d.color[2], d.opacity},
                             render::FootstepQuad::Shape::Drop});
        }
        footstep_renderer().draw(cmd, m, fog, quads);
    }
    // The light shafts' lights for the main view from `eye` (`view_projection`):
    // those game::ShaftLights picks, faded; false if none.
    bool update_shafts(const glm::mat4& view_projection, const glm::vec3& eye, float time) {
        const formats::ViewVisibility* seen = view_visibility({eye.x, eye.y, eye.z}, to_array(view_projection));
        // On the screen or near its edge (render::LightShafts fades those
        // past it), in front of the eye, in its PVS.
        const auto in_view = [&](const formats::BspWorldLight& l) {
            const glm::vec4 clip = view_projection * glm::vec4(l.origin[0], l.origin[1], l.origin[2], 1.0f);
            if (clip.w < 8.0f) {
                return false;
            }
            const float margin = 1.0f + 2.0f * render::LightShafts::kOffScreen;
            return std::abs(clip.x / clip.w) < margin && std::abs(clip.y / clip.w) < margin &&
                   (!seen || seen->cluster(l.cluster));
        };
        const std::span<const float> styles =
            settings_.style_values ? std::span<const float>(*settings_.style_values) : std::span<const float>{};
        shaft_lights_.update(bsp_.world_lights, {eye.x, eye.y, eye.z}, styles, in_view,
                             shaft_clock_ >= 0.0f ? std::clamp(time - shaft_clock_, 0.0f, 0.25f) : 0.0f);
        shaft_clock_ = time;
        shaft_draw_.clear();
        for (const game::ShaftLight& s : shaft_lights_.lights()) {
            render::LightShafts::Light l;
            l.origin = {s.origin[0], s.origin[1], s.origin[2]};
            // Without its style: the rays come from its fixture as drawn,
            // which does not flicker, so neither do they.
            const formats::BspWorldLight& w = bsp_.world_lights[s.light];
            const float brightest = std::max({w.intensity[0], w.intensity[1], w.intensity[2], 1e-6f});
            const float k = game::shaft_strength(w.intensity) / brightest;
            l.color = {w.intensity[0] * k, w.intensity[1] * k, w.intensity[2] * k};
            l.weight = s.weight;
            l.direction = {s.direction[0], s.direction[1], s.direction[2]};
            l.spot = s.spot;
            l.cos_outer = s.cos_outer;
            shaft_draw_.push_back(l);
        }
        return !shaft_draw_.empty();
    }
    render::Bloom& bloom() {
        if (!bloom_) {
            bloom_ = std::make_unique<render::Bloom>(device_);
        }
        return *bloom_;
    }
    static constexpr float kBloomThreshold = 0.7f; // What the brightest channel has past this glows.
    static constexpr float kBloomStrength = 0.6f;
    // Tone mapped (OpenBL's), the glow is added before the curve, so none of
    // it is lost to clipping over bright parts: less of it gives as much glow.
    static constexpr float kBloomStrengthToneMapped = 0.4f;
    std::map<std::string, std::unique_ptr<rhi::Texture>> overlay_masks_; // Read once each; null if unreadable.
    // A ScreenFeedback overlay's $masktexture (effects/Obfuscate_overlay,
    // effects/Bloodshield_overlay), a .tth/.ttz pair as the game ships
    // textures; null if it cannot be read.
    const rhi::Texture* overlay_mask(const std::string& name) {
        const auto [it, fresh] = overlay_masks_.try_emplace(name);
        if (fresh) {
            const std::string path = "materials/effects/" + name;
            if (const auto tth = gfs_.read(path + ".tth")) {
                try {
                    const auto ttz = gfs_.read(path + ".ttz");
                    auto vtf = formats::assemble_vtf(*tth, ttz ? std::optional(std::span<const std::byte>(*ttz))
                                                               : std::nullopt);
                    it->second = render::upload_vtf(device_, formats::VtfTexture::parse(std::move(vtf.data)));
                } catch (const std::exception& e) {
                    std::cout << "effects/" << name << ": " << e.what() << "\n";
                }
            } else {
                std::cout << "effects/" << name << ": not found\n";
            }
        }
        return it->second.get();
    }
    const vfs::GameFileSystem& gfs_;
    bool water_targets_ = true; // false: water without reflection and refraction (--no-water).
    render::Fog world_fog_; // From worldspawn.
    const formats::BspFile& bsp_; // The session's.
    // Per leaf: whether the sky is seen from it (engine.dll's load-time pass;
    // BspFile::sky_visible_leaves).
    const std::vector<bool> sky_leaves_ = bsp_.sky_visible_leaves();
    std::unique_ptr<formats::ZipArchive> pak_;
    std::unique_ptr<render::AssetSource> assets_;
    // The renderers: the render thread draws with them while the main
    // thread runs the next frame on, so they are reached through Drawn<>
    // (render_thread.hpp), whose use on the main thread waits for the
    // drawing first.
    viewer::Drawn<render::MaterialSystem> materials_;
    viewer::Drawn<render::WorldRenderer> world_;
    viewer::Drawn<render::PropRenderer> props_;
    bool at_computer_ = false; // The player is at a computer's screen.
    viewer::Drawn<render::SkyRenderer> sky_;
    viewer::Drawn<render::CharacterRenderer> characters_;
    viewer::Drawn<render::ParticleRenderer> particles_;
    viewer::Drawn<render::SpriteRenderer> sprites_;
    viewer::Drawn<render::RopeRenderer> ropes_;
    viewer::Drawn<render::BeamRenderer> beams_; // env_beam (docs/scripting/beams.md).
    viewer::Drawn<render::ShardRenderer> shards_; // Breaking glass's shards.
    // The map's func_breakable_surf, the panes each was last drawn with, and
    // the shards of their breaks (update_glass).
    std::vector<sim::EntityId> glass_ids_;
    std::map<sim::EntityId, sim::GlassPanes> glass_shown_;
    game::GlassShards glass_shards_{1234};
    float shard_clock_ = -1.0f;
    // Realistic glass (OpenBL's; docs/RENDERING.md#realistic-glass): the
    // view's copy as it is drawn, and the hits the map's panes have taken.
    std::unique_ptr<render::GlassScene> glass_scene_;
    render::GlassView glass_view_;
    std::unique_ptr<render::GlassDebrisRenderer> debris_renderer_;
    // Its windows broken (docs/RENDERING.md#breaking-glass): each cut into
    // pieces as it breaks, and the pieces broken out.
    std::map<sim::EntityId, game::BrokenWindow> broken_windows_;
    game::GlassDebris glass_debris_{4321};
    game::GlassSounds glass_sounds_{4321};
    bool glass_pieces_ = false; // How the broken windows are drawn now: so, or as the original's.
    std::vector<render::GlassHit> glass_hits_;
    std::minstd_rand glass_rng_{77}; // Its own: the game's dice are not to change by it.
    std::uint32_t glass_blow_ = 0; // The attack whose swing last cracked a pane.
    // Cracks where the player's swing met a pane: once a swing, where the
    // fist or the weapon met it (`exact`) rather than where the blow at a
    // breakable is worked out.
    void crack_glass_by_blow(const sim::Trace& t, bool exact) {
        const bool again = glass_blow_ == fighter_.count() && !glass_hits_.empty();
        if (again && !exact) {
            return;
        }
        if (crack_glass(t, false)) {
            if (again) {
                glass_hits_.erase(glass_hits_.end() - 2);
            }
            glass_blow_ = fighter_.count();
        }
    }
    // Cracks where `t` struck a pane, a bullet's or a blow's; false: not
    // glass, or the option is off.
    bool crack_glass(const sim::Trace& t, bool bullet) {
        if (!options_ || !options_->realistic_glass || !world_ || t.fraction >= 1.0f || !world_->glass_surface(t.texinfo)) {
            return false;
        }
        if (t.entity > 0) {
            if (const auto panes = sim::glass_panes(*simulation_, static_cast<sim::EntityId>(t.entity)); panes && panes->broken) {
                return true; // Broken already: its pieces show it.
            }
        }
        const auto between = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(glass_rng_); };
        render::GlassHit hit;
        hit.entity = t.entity > 0 ? t.entity : -1;
        hit.at = world_->map_point(hit.entity, t.end);
        hit.seed = between(1.0f, 99.0f);
        hit.radius = bullet ? between(7.0f, 11.0f) : between(12.0f, 17.0f);
        hit.cracks = std::floor(bullet ? between(11.0f, 16.0f) : between(8.0f, 12.0f));
        hit.hole = bullet ? between(0.35f, 0.5f) : 0.0f;
        constexpr std::size_t kKept = 64;
        if (glass_hits_.size() >= kKept) {
            glass_hits_.erase(glass_hits_.begin());
        }
        glass_hits_.push_back(hit);
        return true;
    }
    // A func_breakable of glass broken (a cabinet's pane, a mirror): its
    // glass in pieces of realistic glass, and its sound; false: it has none,
    // or the option is off (docs/RENDERING.md#breaking-glass).
    bool break_glass_brush(const sim::World::BreakModel& b) {
        const sim::Entity* e = simulation_->entity(b.source);
        if (!glass_pieces_ || !world_ || !e || !(b.flags & 1)) {
            return false;
        }
        const std::string model(e->value("model"));
        if (model.size() < 2 || model[0] != '*') {
            return false;
        }
        const auto painted = [&](std::int32_t texinfo) {
            if (world_->glass_surface(texinfo)) {
                return true;
            }
            // Opaque glass: a mirror.
            const std::int32_t texdata = bsp_.texinfos[static_cast<std::size_t>(texinfo)].texdata;
            return texdata >= 0 && formats::normalize_game_path(bsp_.texdatas[static_cast<std::size_t>(texdata)].material)
                                           .find("glass/mirror") != std::string::npos;
        };
        const auto whole = game::glass_brush(bsp_, static_cast<std::size_t>(std::atoi(model.c_str() + 1)), e->position(), painted);
        if (!whole) {
            return false;
        }
        const float width = whole->panel_width, height = whole->panel_height;
        formats::Vec3 middle{};
        for (std::size_t k = 0; k < 3; ++k) {
            middle[k] = whole->corner[k] + whole->right[k] * width * 0.5f + whole->up[k] * height * 0.5f;
        }
        sim::World::Shatter s;
        s.origin = whole->corner;
        s.width = width;
        s.height = height;
        s.force = b.force;
        s.force_origin = b.struck.value_or(middle);
        // Set in something solid (a cabinet's hull has no hollow): what goes
        // in comes back out of its open side.
        const auto buried = [&](float out) {
            const formats::Vec3 p{middle[0] + whole->normal[0] * out, middle[1] + whole->normal[1] * out,
                                  middle[2] + whole->normal[2] * out};
            return simulation_->trace(p, p, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid).start_solid;
        };
        const bool front = buried(8.0f), back = buried(-8.0f);
        if (front != back) {
            const float side = front ? -1.0f : 1.0f;
            const float into = (s.force[0] * whole->normal[0] + s.force[1] * whole->normal[1] + s.force[2] * whole->normal[2]) * side;
            const float turn = std::max(std::abs(into) * 0.3f, 150.0f) - into;
            for (std::size_t k = 0; k < 3; ++k) {
                s.force[k] += whole->normal[k] * side * turn;
            }
        }
        const auto along = [&](const formats::Vec3& a) {
            return (s.force_origin[0] - whole->corner[0]) * a[0] + (s.force_origin[1] - whole->corner[1]) * a[1] +
                   (s.force_origin[2] - whole->corner[2]) * a[2];
        };
        const game::GlassPoint hit{std::clamp(along(whole->right), 0.0f, width), std::clamp(along(whole->up), 0.0f, height)};
        const game::BrokenWindow window(*whole, hit, 7919u + static_cast<std::uint32_t>(b.source));
        sim::GlassPanes none = *whole;
        none.solid.reset();
        glass_debris_.throw_out(window, window.gone(&*whole, none), none, s);
        glass_sounds_.broke(middle, width * height, true, e->output_sends("OnBreak", "PlaySound"));
        std::erase_if(glass_hits_, [&](const render::GlassHit& h) { return h.entity == static_cast<std::int32_t>(b.source); });
        return true;
    }
    // A window broken, or broken further, in pieces of realistic glass
    // (OpenBL's; docs/RENDERING.md#breaking-glass): those its panes no
    // longer hold are thrown by the breaks that took them. `before`: as it
    // was last shown (none: a game just loaded, or the option turned on,
    // which throws nothing).
    void show_broken_window(sim::EntityId id, const std::optional<sim::GlassPanes>& before, const sim::GlassPanes& now,
                            const std::vector<sim::World::Shatter>& shatters) {
        const auto on_glass = [&](const formats::Vec3& p) {
            const formats::Vec3 d{p[0] - now.corner[0], p[1] - now.corner[1], p[2] - now.corner[2]};
            return std::array<float, 3>{d[0] * now.right[0] + d[1] * now.right[1] + d[2] * now.right[2],
                                        d[0] * now.up[0] + d[1] * now.up[1] + d[2] * now.up[2],
                                        d[0] * now.normal[0] + d[1] * now.normal[1] + d[2] * now.normal[2]};
        };
        const float width = static_cast<float>(now.wide) * now.panel_width, height = static_cast<float>(now.high) * now.panel_height;
        // The breaks on this glass.
        std::vector<const sim::World::Shatter*> mine;
        for (const sim::World::Shatter& s : shatters) {
            const auto at = on_glass(s.origin);
            if (std::abs(at[2]) < 2.0f && at[0] > -2.0f && at[1] > -2.0f && at[0] < width + 2.0f && at[1] < height + 2.0f) {
                mine.push_back(&s);
            }
        }
        auto window = broken_windows_.find(id);
        if (window == broken_windows_.end()) {
            // Cut round where it was struck: the break's, else (a fist's,
            // which shatters nothing) the last crack on it, else the
            // middle of what is gone.
            game::GlassPoint hit{width * 0.5f, height * 0.5f};
            float x = 0, y = 0, n = 0;
            for (int w = 0; w < now.wide; ++w) {
                for (int h = 0; h < now.high; ++h) {
                    if (!now.pane(w, h)) {
                        x += static_cast<float>(w) + 0.5f;
                        y += static_cast<float>(h) + 0.5f;
                        n += 1.0f;
                    }
                }
            }
            if (n > 0) {
                hit = {x / n * now.panel_width, y / n * now.panel_height};
            }
            const auto crack = std::find_if(glass_hits_.rbegin(), glass_hits_.rend(), [&](const render::GlassHit& h) {
                return h.entity == static_cast<std::int32_t>(id);
            });
            if (!mine.empty() || crack != glass_hits_.rend()) {
                const auto at = on_glass(!mine.empty() ? mine.front()->force_origin : crack->at);
                hit = {std::clamp(at[0], 0.0f, width), std::clamp(at[1], 0.0f, height)};
            }
            window = broken_windows_.emplace(id, game::BrokenWindow(now, hit, 7919u + static_cast<std::uint32_t>(id))).first;
            // The cracks where it was struck are the pieces' now.
            std::erase_if(glass_hits_, [&](const render::GlassHit& h) { return h.entity == static_cast<std::int32_t>(id); });
        }
        if (!mine.empty()) {
            // Each piece gone, to the break over it (or the first).
            std::vector<std::vector<std::size_t>> thrown(mine.size());
            for (const std::size_t piece : window->second.gone(before ? &*before : nullptr, now)) {
                const game::GlassPoint c = window->second.pieces()[piece].centre();
                std::size_t by = 0;
                for (std::size_t i = 0; i < mine.size(); ++i) {
                    const auto at = on_glass(mine[i]->origin);
                    if (c[0] >= at[0] - 0.1f && c[1] >= at[1] - 0.1f && c[0] <= at[0] + mine[i]->width + 0.1f &&
                        c[1] <= at[1] + mine[i]->height + 0.1f) {
                        by = i;
                        break;
                    }
                }
                thrown[by].push_back(piece);
            }
            float area = 0, x = 0, y = 0; // Of what goes, for its sound.
            for (std::size_t i = 0; i < mine.size(); ++i) {
                glass_debris_.throw_out(window->second, thrown[i], now, *mine[i]);
                for (const std::size_t piece : thrown[i]) {
                    const game::GlassPolygon& p = window->second.pieces()[piece];
                    const game::GlassPoint c = p.centre();
                    const float a = p.area();
                    area += a;
                    x += c[0] * a;
                    y += c[1] * a;
                }
            }
            if (area > 0) {
                x /= area;
                y /= area;
                formats::Vec3 at{};
                for (std::size_t k = 0; k < 3; ++k) {
                    at[k] = now.corner[k] + now.right[k] * x + now.up[k] * y;
                }
                const bool first = !before || before->solid.count() >= static_cast<std::size_t>(before->wide * before->high);
                const sim::Entity* e = simulation_->entity(id);
                // (Its OnBreak has fired with this very break, or a fist's before.)
                const bool scripted = e && e->output_sends("OnBreak", "PlaySound") && (!before || !before->broken);
                glass_sounds_.broke(at, area, first, scripted);
            }
        }
        std::vector<render::GlassCell> cells;
        for (game::FramedGlass& f : window->second.framed(now)) {
            cells.push_back({std::move(f.corners), std::move(f.sides), f.lean});
        }
        world_->set_broken_glass(static_cast<std::int32_t>(id), cells);
    }
    // Breakable glass (docs/scripting/props.md#func_breakable_surf): each
    // one's pieces handed to the world's drawing whenever its panes change,
    // and the shards of the breaks thrown and moved on the world's clock as
    // seen from `eye` (the original's client moves them as it draws them).
    void update_glass(float time, const formats::Vec3& eye) {
        const bool realistic = options_ && options_->realistic_glass;
        if (realistic != glass_pieces_) {
            glass_pieces_ = realistic;
            glass_shown_.clear(); // Drawn again the other way.
            broken_windows_.clear();
            glass_debris_.clear();
            glass_shards_.clear();
        }
        const std::vector<sim::World::Shatter> shatters = simulation_->take_shatters();
        for (const sim::EntityId id : glass_ids_) {
            const auto panes = sim::glass_panes(*simulation_, id);
            if (!panes) {
                continue;
            }
            const auto shown = glass_shown_.find(id);
            if (shown != glass_shown_.end() && shown->second.broken == panes->broken &&
                shown->second.solid == panes->solid && shown->second.wide == panes->wide &&
                shown->second.high == panes->high) {
                continue;
            }
            std::optional<sim::GlassPanes> before;
            if (shown != glass_shown_.end()) {
                before = shown->second;
            }
            glass_shown_[id] = *panes;
            if (!panes->broken) {
                world_->clear_broken_glass(static_cast<std::int32_t>(id));
                broken_windows_.erase(id);
                continue;
            }
            if (realistic) {
                show_broken_window(id, before, *panes, shatters);
                continue;
            }
            std::vector<render::GlassPiece> pieces;
            for (const game::GlassPiece& p : game::broken_glass_pieces(*panes, static_cast<std::uint32_t>(id))) {
                pieces.push_back({p.corners, p.uv, game::glass_piece_material(p.texture)});
            }
            world_->set_broken_glass(static_cast<std::int32_t>(id), pieces);
        }
        // What the shards bounce off: MASK_SOLID_BRUSHONLY (0x400b).
        const auto solid = [&](const formats::Vec3& a, const formats::Vec3& b) {
            return simulation_->trace(a, b, {0, 0, 0}, {0, 0, 0},
                                      sim::contents::Solid | sim::contents::Window | sim::contents::Grate |
                                          sim::contents::Moveable);
        };
        const auto trace = [&](const formats::Vec3& a, const formats::Vec3& b) {
            const sim::Trace t = solid(a, b);
            return game::GlassShards::Hit{t.fraction, t.normal};
        };
        if (!realistic) {
            for (const sim::World::Shatter& s : shatters) {
                glass_shards_.add(s, trace);
            }
        }
        const float dt = shard_clock_ >= 0.0f && time >= shard_clock_ ? time - shard_clock_ : 0.0f;
        shard_clock_ = time;
        std::vector<game::ShardQuad> quads;
        glass_shards_.step(dt, eye, trace, quads);
        glass_debris_.step(dt, [&](const formats::Vec3& a, const formats::Vec3& b) {
            sim::Trace t = solid(a, b);
            if (t.start_solid) {
                // Out of a cabinet's hull, a grille or its own brush, but
                // not through the floor under them.
                t = simulation_->trace(a, b, {0, 0, 0}, {0, 0, 0}, sim::contents::Solid | sim::contents::SkipProps);
            }
            return game::GlassDebris::Hit{t.fraction, t.normal, t.start_solid};
        });
        if (realistic) {
            for (const game::GlassSounds::Cue& cue : glass_sounds_.update(dt, glass_debris_.landings())) {
                sim::Sound sound;
                sound.path = cue.path;
                sound.part = cue.part;
                sound.origin = cue.at;
                sound.volume = cue.volume;
                sound.pitch = cue.pitch;
                sound.soundlevel = cue.soundlevel;
                simulation_->start_sound(std::move(sound));
            }
        }
        record_.glass_debris.clear();
        for (game::GlassDebris::Drawn& d : glass_debris_.drawn()) {
            render::GlassDebrisDraw out;
            out.id = d.id;
            out.mesh = std::move(d.mesh);
            out.origin = d.origin;
            for (const game::GlassDebris::Pose& p : d.poses) {
                out.poses.push_back({p.rows, p.fade});
            }
            record_.glass_debris.push_back(std::move(out));
        }
        record_.shards.clear();
        for (const game::ShardQuad& q : quads) {
            record_.shards.push_back({q.corner, q.right, q.up, q.color, game::glass_shard_material(q.material)});
        }
    }
    viewer::Drawn<render::DetailPropRenderer> detail_props_;
    bool draw_sprites_ = true; // false: --no-sprites.
    bool prop_fade_ = true;    // false: --no-prop-fade.
    bool area_portals_ = true; // false: --no-area-portals (every portal stays open).
    formats::BspDrawOrder draw_order_{bsp_}, sky_draw_order_{bsp_};
    formats::BspDrawOrder reflection_draw_order_{bsp_}, reflection_sky_draw_order_{bsp_};
    bool drawing_reflection_ = false; // The view being drawn is the water's reflection.
    bool drawing_cubemap_ = false;    // The view being drawn is a cubemap's face (View::cubemap).
    // draw_cubemaps' view, multisampled; and whether the map's first frame
    // is still to draw them.
    static constexpr std::uint32_t kCubemapSamples = 4;
    std::unique_ptr<rhi::RenderTarget> cubemap_target_;
    bool cubemaps_pending_ = false;
    static constexpr std::size_t kCubemapsPerFrame = 24;
    std::size_t cubemaps_drawn_ = 0;
    std::optional<render::LightStyles> light_styles_; // Set once the map is parsed.
    std::array<float, render::LightStyles::kCount> frame_styles_{};
    // The stealth's light samples, one a frame in turn (set_player_light).
    std::array<float, 3> stealth_samples_{};
    std::size_t stealth_sample_ = 0;
    game::Session& session_;
    viewer::Simulated<sim::World> simulation_; // The session's world for this map (never read by record()).
    bool map_changed_ = false;
    std::vector<std::string> console_; // take_console's.
    void take_script_console() {
        for (std::string& line : session_.scripts().take_console_commands()) {
            console_.push_back(std::move(line));
        }
    }
    std::optional<float> simulation_clock_ = 0.0f; // Scene time it has run to (it starts at 0).
    std::uint64_t simulation_revision_ = UINT64_MAX;
    bool drew_between_ = false; // Physics bodies were drawn between ticks last frame.
    bool walking_ = false;
    bool staged_ = false; // A scene has the player: a controller NPC, or a camera track.
    // A map's camera_cinematic has the view: true, the body drawn as in a
    // scene (spawnflag 2); false, not drawn at all, nor in third person.
    std::optional<bool> shot_body_;
    game::BossBars boss_bars_;
    game::DamageFloaters floaters_;
    sim::EntityId still_speaking_ = sim::kNoEntity;
    std::vector<std::string> npc_hurts_; // --hurt-npc, not yet due.
    std::vector<std::string> player_hurts_; // --hurt with a time, not yet due.
    float zombie_grab_at_ = -1.0f;       // --zombie-grab, not yet due (-1: none).
    std::vector<game::DamageFloaters::Drawn> floaters_drawn_;
    // The player's view and body (docs/CAMERA.md).
    game::CameraMode camera_mode_;
    game::ThirdPersonCamera third_person_;
    // The camera's place less the eyes this frame (0 in first person): client.dll's arm (CInput +0x164).
    glm::vec3 third_person_arm_{0.0f};
    game::ViewBob view_bob_;
    // How Obfuscate's cover shows now (the body, the view model and the
    // screen's overlay follow it), when it was last moved on, and how
    // strongly its highlight goes over the body drawn this frame.
    game::ObfuscateLook obfuscate_look_;
    game::InsightFocus insight_;                   // Auspex's focus.
    std::optional<sim::EntityId> insight_body_;    // The body drawn in highlights/insight.
    float obfuscate_look_time_ = 0.0f;
    float body_cover_ = 0.0f;
    // The main view last drawn held refracting particles.
    bool particles_refracting_ = false;
    std::optional<game::CameraView> player_view_;
    formats::Vec3 player_view_feet_{}; // Where the player stood when it was placed.
    game::BodyAnimator body_animator_;
    // Melee with the fists (docs/scripting/melee.md).
    // A fist's blow landing on an NPC (docs/scripting/melee.md#resolution):
    // the original's rolls, then a dodge or block for an NPC able to, else
    // the damage onto its sheet; printed, as NPCs do not react yet.
    // Where a blow or a shot lands, for its impact
    // (docs/scripting/damage.md#impact-effects).
    struct ImpactHit {
        formats::Vec3 point{};  // Where it strikes.
        formats::Vec3 normal{}; // The surface's normal there: the effect's forward.
        char material = 0;      // The surface's gamematerial.
        const formats::SurfaceProperty* surface = nullptr; // Its sounds.
        sim::EntityId victim = sim::kNoEntity; // A character struck (its soak and shield).
        // A character's body (an NPC's entity, kPlayerBody) and the bone the
        // effect follows; -1: none (it stays where it starts).
        std::int32_t body = -1;
        std::string bone;
    };
    // A character struck where `point` is, from the direction `along`: on
    // its model's $surfaceprop, following the bone of its hitbox `hitbox`
    // of the first set (0 for a blow: MeleeHit's trace, 0x10343f7b; a shot's
    // the one it meets).
    ImpactHit character_hit(sim::EntityId victim, std::int32_t body, const std::string& model,
                            const formats::Vec3& point, const formats::Vec3& normal, std::int32_t bone = -1) {
        ImpactHit hit;
        hit.point = point;
        hit.normal = normal;
        hit.victim = victim;
        hit.body = body;
        const formats::MdlFile* mdl = hitbox_model(model);
        hit.surface = &simulation_->surface_properties().find(mdl && !mdl->surface_prop.empty() ? mdl->surface_prop
                                                                                              : std::string("flesh"));
        hit.material = hit.surface->game_material;
        if (bone < 0 && mdl && !mdl->hitbox_sets.empty() && !mdl->hitbox_sets[0].hitboxes.empty()) {
            bone = mdl->hitbox_sets[0].hitboxes[0].bone;
        }
        if (mdl && bone >= 0 && static_cast<std::size_t>(bone) < mdl->bones.size()) {
            hit.bone = mdl->bones[static_cast<std::size_t>(bone)].name;
        }
        return hit;
    }
    // A surface struck by a line (the world, a prop, a breakable): its
    // texture's material, else the entity's model's $surfaceprop.
    ImpactHit surface_hit(const sim::Trace& t) {
        ImpactHit hit;
        hit.point = t.end;
        hit.normal = t.normal;
        hit.surface = &simulation_->surface(t.texinfo);
        if (t.texinfo < 0 && t.entity > 0) {
            if (const sim::Entity* e = simulation_->entity(static_cast<sim::EntityId>(t.entity))) {
                if (const formats::MdlFile* mdl = hitbox_model(std::string(e->value("model")));
                    mdl && !mdl->surface_prop.empty()) {
                    hit.surface = &simulation_->surface_properties().find(mdl->surface_prop);
                }
            }
        }
        hit.material = hit.surface->game_material;
        return hit;
    }
    // The impact (UTIL_ImpactTrace, 0x101cfef0, as the client shows it,
    // C_TEGunshotDecal::PostDataUpdate 0x10039190): the impact table's
    // effect for the material (soaked, flesh shows its soak) and `item`,
    // its x axis along the surface's normal, on a character following the
    // bone struck, elsewhere where it struck; and the surface's impact
    // sound for the item's group and `kind`. *OpenBL's:* no tint by the
    // light there.
    void show_impact(const ImpactHit& hit, std::string_view item, sim::ImpactOutcome kind) {
        const sim::Character* victim = hit.victim != sim::kNoEntity ? simulation_->character(hit.victim) : nullptr;
        if (hit.surface) {
            sim::play_impact_sound(*simulation_, *hit.surface, sim::impact_group(*simulation_, item), kind, sim::kNoEntity,
                                   hit.point, victim && sim::impact_blood_shield(*victim));
        }
        if (!particles_) {
            return;
        }
        // Without Combat Effects, none but on a character (client.dll 0x1003955e).
        if (!combat_effects_ && !victim && hit.body == -1) {
            return;
        }
        const char material = sim::impact_material(hit.material, kind, victim);
        const std::string effect = sim::impact_particle(*simulation_, material, item);
        if (effect.empty()) {
            return;
        }
        // Realistic glass (OpenBL's): crumbs of it, for the flat white
        // flecks of the effect (docs/RENDERING.md#breaking-glass).
        if (material == 'Y' && hit.body == -1 && glass_pieces_) {
            glass_debris_.chip(hit.point, hit.normal, 14);
            return;
        }
        const formats::Vec3& n = hit.normal;
        const float pitch = -std::asin(std::clamp(n[2], -1.0f, 1.0f)) * 57.29577951308232f;
        const float yaw = std::atan2(n[1], n[0]) * 57.29577951308232f;
        const auto index = particles_->add(effect, {hit.point[0], hit.point[1], hit.point[2]}, {pitch, yaw, 0.0f});
        if (!index) {
            return;
        }
        const float until = simulation_clock_.value_or(0.0f) + 3.0f;
        if (hit.body != -1 && !hit.bone.empty() && characters_) {
            if (const auto at = characters_->bone_position(hit.body, hit.bone)) {
                timed_effects_.push_back(CharacterEffect{*index, hit.body, hit.bone, false, CharacterEffect::Screen::No,
                                                         {hit.point[0] - (*at)[0], hit.point[1] - (*at)[1],
                                                          hit.point[2] - (*at)[2]},
                                                         until});
                place_effect(timed_effects_.back());
                return;
            }
        }
        timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No, {0, 0, 0}, until});
        timed_effects_.back().fixed = {hit.point[0], hit.point[1], hit.point[2]};
    }
    // The point where a blow at an NPC's box meets it, and the normal of
    // the box's face there (the hull its melee ray is clipped to).
    static formats::Vec3 box_face_normal(const formats::Vec3& at, const formats::Vec3& lo, const formats::Vec3& hi) {
        int axis = 0;
        float best = -1.0f, sign = 1.0f;
        for (int k = 0; k < 3; ++k) {
            const float half = std::max((hi[k] - lo[k]) * 0.5f, 1e-3f);
            const float d = (at[k] - (lo[k] + hi[k]) * 0.5f) / half;
            if (std::abs(d) > best) {
                best = std::abs(d);
                axis = k;
                sign = d < 0 ? -1.0f : 1.0f;
            }
        }
        formats::Vec3 n{0, 0, 0};
        n[axis] = sign;
        return n;
    }
    // The blood a hit puts on the walls behind its victim (TraceBleed,
    // docs/scripting/damage.md#decals): its stains, each along the hit from
    // where it struck, jittered, up to 172 units on, on the world's brushes.
    void bleed(const formats::Vec3& at, const formats::Vec3& along, int bits, float amount, sim::EntityId victim) {
        if (!world_) {
            return;
        }
        const sim::Bleed b = sim::trace_bleed(bits, amount);
        std::uniform_real_distribution<float> jitter(-b.noise, b.noise);
        for (int i = 0; i < b.stains; ++i) {
            formats::Vec3 dir = along;
            for (float& v : dir) {
                v += jitter(melee_rng_);
            }
            const formats::Vec3 end{at[0] + dir[0] * sim::kBleedReach, at[1] + dir[1] * sim::kBleedReach,
                                    at[2] + dir[2] * sim::kBleedReach};
            const sim::Trace t = simulation_->trace(at, end, {0, 0, 0}, {0, 0, 0},
                                                    sim::contents::Solid | sim::contents::Window | sim::contents::Grate,
                                                    victim);
            if (!t.start_solid && t.fraction < 1.0f && t.entity <= 0) {
                // A combat decal: Combat Effects' tip names blood splatters.
                world_->add_decal(sim::blood_stain(melee_rng_), t.end, 4.0f, t.normal, -1, true);
            }
        }
    }
    // A gun's shots' damage bits as TraceBleed reads them: its ammunition's
    // (FireBullets puts them in the place of its Dmg's, 0x10268950): a
    // bullet's, but the flamethrower's burn.
    static int gun_bleed_bits(std::string_view gun) {
        return formats::iequals(gun, "item_w_flamethrower") ? sim::damage_bits::Burn : sim::damage_bits::Bullet;
    }
    static formats::Vec3 unit(const formats::Vec3& v) {
        const float d = std::max(std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), 1e-3f);
        return {v[0] / d, v[1] / d, v[2] / d};
    }
    // A blow or a shot at something that is not a character (a physics
    // prop): the weapon's dice as the points, with its damage bits, from the
    // player's middle (docs/scripting/physics.md#damage). False if it takes none.
    // `shot_points`: a gun's damage (sim::ranged_damage); a blow's is its
    // dice and the player's stat its Dmg names (sim::blow_dice).
    // `line`: what it came along (sim::Entity::Damage::line), the start to
    // where it struck: breakable glass breaks there.
    bool strike_prop(const sim::Player& player, sim::EntityId id, const sim::MeleeWeapon& weapon,
                     std::optional<float> shot_points, const std::array<formats::Vec3, 2>& line) {
        const formats::Vec3 f = player.feet(), lo = player.mins(), hi = player.maxs();
        const formats::Vec3 middle{f[0] + (lo[0] + hi[0]) * 0.5f, f[1] + (lo[1] + hi[1]) * 0.5f,
                                   f[2] + (lo[2] + hi[2]) * 0.5f};
        const float points =
            shot_points.value_or(static_cast<float>(sim::blow_dice(player.character(), weapon)));
        // What TraceAttack pushes a physics object by (x 10 along the line):
        // a shot's lethality, a blow's dice.
        const sim::Character* me = player.character();
        const float trace_push =
            !shot_points ? points : me ? static_cast<float>(sim::ranged_lethality(*me, weapon)) : 1.0f;
        if (!simulation_->damage(id, {points, weapon.damage.bits, middle, player.id(), line, trace_push})) {
            return false;
        }
        simulation_->note_combat();
        std::cout << "struck " << simulation_->entity(id)->classname() << " for " << points << "\n";
        return true;
    }
    // Tracers (docs/scripting/damage.md#tracers), a tracer every shot
    // (MakeTracer, 0x10267260; the client's C_TETracer, 0x10040a60):
    // another's shot, Half-Life 2's FX_Tracer (0x100d9da0), a streak 64 to
    // 128 units long, 0.75 to 0.9 wide, running at 5000 units a second from
    // the muzzle to where it struck; the player's own, FX_PlayerTracer
    // (0x100d9830), a line 256 to 1024 long, 6 to 12 wide, from 0 to 8
    // units along the shot, there for a frame. Neither for a shot of under
    // 256 units. effects/spark, added to what is behind.
    struct Tracer {
        formats::Vec3 start{}, dir{};
        float dist = 0, length = 0, width = 0, speed = 0, born = 0, life = 0;
        bool drawn = false; // The player's: gone once drawn.
    };
    std::vector<Tracer> tracers_;
    std::mt19937 tracer_rng_{5000};
    void add_tracer(const formats::Vec3& from, const formats::Vec3& to, bool player_own, float now) {
        formats::Vec3 dir{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float dist = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        if (dist < 256.0f) {
            return;
        }
        for (float& c : dir) {
            c /= dist;
        }
        auto uniform = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(tracer_rng_); };
        Tracer t;
        t.dir = dir;
        t.born = now;
        if (player_own) {
            const float skip = uniform(0.0f, 8.0f);
            t.start = {from[0] + dir[0] * skip, from[1] + dir[1] * skip, from[2] + dir[2] * skip};
            t.length = std::min(dist, uniform(256.0f, 1024.0f));
            t.dist = t.length;
            t.width = uniform(6.0f, 12.0f);
            t.life = 0.01f;
        } else {
            t.start = from;
            t.dist = dist;
            t.length = uniform(64.0f, 128.0f);
            t.width = uniform(0.75f, 0.9f);
            t.speed = 5000.0f;
            t.life = (dist + t.length) / t.speed; // The tail runs its course too.
        }
        tracers_.push_back(t);
    }
    // The tracers in flight now, as beams; those done are dropped.
    void tracer_beams(float now, std::vector<render::BeamDraw>& out) {
        std::erase_if(tracers_, [&](const Tracer& t) {
            return t.speed > 0 ? now - t.born > t.life : (t.drawn && now - t.born > t.life);
        });
        for (Tracer& t : tracers_) {
            float head = t.dist, tail = 0.0f;
            if (t.speed > 0) {
                head = std::clamp((now - t.born) * t.speed, 0.0f, t.dist);
                tail = std::clamp((now - t.born) * t.speed - t.length, 0.0f, t.dist);
                if (head - tail < 0.5f) {
                    continue;
                }
            }
            t.drawn = true;
            const formats::Vec3& a = t.start;
            out.push_back({{a[0] + t.dir[0] * tail, a[1] + t.dir[1] * tail, a[2] + t.dir[2] * tail},
                           {a[0] + t.dir[0] * head, a[1] + t.dir[1] * head, a[2] + t.dir[2] * head},
                           t.width, 0.0f, {1, 1, 1, 1}, "effects/spark", 0.0f, false, false});
        }
    }
    // A blow at a prop or a breakable: its damage, and its impact, crit if
    // it takes the damage, else soak. *OpenBL's* where: the line from the
    // player's middle to the middle of its box, where it meets it (the
    // original hands MeleeHit a trace whose point, normal and surface are
    // never filled, 0x10343eb0).
    void blow_on_prop(const sim::Player& player, sim::EntityId id, const formats::Vec3& lo, const formats::Vec3& hi) {
        const formats::Vec3 f = player.feet(), plo = player.mins(), phi = player.maxs();
        const formats::Vec3 middle{f[0] + (plo[0] + phi[0]) * 0.5f, f[1] + (plo[1] + phi[1]) * 0.5f,
                                   f[2] + (plo[2] + phi[2]) * 0.5f};
        const formats::Vec3 centre{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
        const bool took = strike_prop(player, id, melee_weapon_, std::nullopt, {middle, centre});
        const sim::Trace t = simulation_->trace(middle, centre, {0, 0, 0}, {0, 0, 0},
                                                sim::contents::Solid | sim::contents::Moveable | sim::contents::Window |
                                                    sim::contents::Debris,
                                                player.id());
        ImpactHit hit;
        if (t.entity == static_cast<std::int32_t>(id) && t.fraction < 1.0f) {
            hit = surface_hit(t);
            crack_glass_by_blow(t, false); // OpenBL's.
        } else {
            sim::Trace at;
            at.end = centre;
            at.entity = static_cast<std::int32_t>(id);
            at.texinfo = -1;
            const float dx = middle[0] - centre[0], dy = middle[1] - centre[1];
            const float d = std::max(std::hypot(dx, dy), 1e-3f);
            at.normal = {dx / d, dy / d, 0.0f};
            hit = surface_hit(at);
        }
        show_impact(hit, wielded_, took ? sim::ImpactOutcome::Crit : sim::ImpactOutcome::Soak);
    }
    std::uint32_t wall_impact_attack_ = 0; // The attack whose swing has struck a wall's impact.
    void resolve_blow(sim::Player& player, sim::EntityId id, const game::MeleeStrike& strike, const formats::Vec3& at) {
        simulation_->note_combat();
        const sim::Entity* e = simulation_->entity(id);
        sim::Character* victim = simulation_->character(id);
        const sim::Character* me = player.character();
        std::cout << "hit " << (e->targetname().empty() ? e->classname() : e->targetname()) << " with "
                  << fighter_.current()->label;
        if (!victim || !me || sim::dead(*victim)) {
            std::cout << "\n";
            return;
        }
        // Its impact where the swing met its box (MeleeHit's, 0x102579f0):
        // landed, crit; blocked or dodged, or soaked to nothing, soak.
        // (OpenBL's blocks stop all the damage, so never norm, a blow
        // landed through a block.)
        const ImpactHit blow_hit = [&] {
            const formats::Vec3 o = e->position();
            const formats::Vec3 lo{o[0] + sim::kNpcHullMins[0], o[1] + sim::kNpcHullMins[1], o[2] + sim::kNpcHullMins[2]};
            const formats::Vec3 hi{o[0] + sim::kNpcHullMaxs[0], o[1] + sim::kNpcHullMaxs[1], o[2] + sim::kNpcHullMaxs[2]};
            return character_hit(id, static_cast<std::int32_t>(id), std::string(e->value("model")), at,
                                 box_face_normal(at, lo, hi));
        }();
        npc_combat_.provoke(*simulation_, id);
        zombies_.provoke(id);
        tzimisce_.provoke(id);
        tzimisce_headclaw_.provoke(id);
        ming_xiao_.provoke(id);
        // A zombie neither dodges nor blocks, and is not knocked back (its
        // template's Disallow_Knockbacks): it flinches, and dies its own
        // way (game::Zombies).
        // (The werewolf neither: CNPC_VWerewolf's dodge, block and reaction
        // hooks do nothing, and it dies its own way, game::Werewolf. Nor the
        // first Tzimisce creation: its model has no block, dodge, flinch or
        // knockback to play, and unarmed as it is, it does not flee; it dies
        // limp, game::Tzimisce. The second neither dodges nor blocks
        // (CNPC_VTzimisceHeadClaw's vt+0x510 says no) nor flees, but is
        // knocked back, game::TzimisceHeadClaw. Nor Ming Xiao: her model
        // has no reaction to play, and her damage forces her own hits,
        // game::MingXiao; she dodges or blocks only as her weapon lets her.
        // Nor her severed tentacles: the grub's model has no dodge, block
        // or knockback to play, and its damage forces its flinch,
        // game::MingXiaoTentacle; it dodges or blocks as its weapon lets it.)
        const bool creation = sim::tzimisce_creation_class(e->classname());
        const bool headclaw = sim::tzimisce_headclaw_class(e->classname());
        const bool ming = sim::ming_xiao_class(e->classname());
        const bool tentacle = sim::ming_xiao_tentacle_class(e->classname());
        const bool zombie = sim::zombie_class(e->classname()) || sim::werewolf_class(e->classname()) ||
                            creation || ming || tentacle;
        sim::MeleeRoll roll;
        const auto aimed = aimed_.find(id);
        const bool warned = aimed != aimed_.end() && aimed->second.first == noticed_;
        if (warned) {
            roll = aimed->second.second; // Rolled as the swing began.
        } else {
            roll = sim::roll_melee(*me, *victim, melee_weapon_, melee_rng_);
        }
        const sim::DefenderReaction reaction = sim::defender_reaction(me->rules().health, roll.margin());
        static constexpr const char* kReactions[] = {"dodges and counters", "dodges", "blocks", "blocks, staggered",
                                                     "is hit"};
        std::cout << ": attack " << roll.attack << " - defence " << roll.defense << " - soak " << roll.soak << " = "
                  << roll.margin();
        const auto& reactions = strike.hit ? &strike.hit->reactions : nullptr;
        // GetRawAttackValue: the weapon feat's value, which throws harder.
        const float raw_attack = static_cast<float>(me->trait(melee_weapon_.feat).value_or(0));
        const bool blocks = ming       ? ming_xiao_.blocks(*simulation_, id, player.feet())
                            : tentacle ? simulation_->can_block(id, player.feet())
                                       : !zombie && !headclaw && simulation_->can_block(id, player.feet());
        if (blocks && sim::avoids(reaction) && !discipline_victims_.doomed(id)) {
            // The NPC dodges or blocks with the weapon it holds; blocked, the
            // attacker recoils.
            const auto item = me->rules().item_defs.find(e->value("additionalequipment"));
            const std::string weapon = item != me->rules().item_defs.end() ? item->second.anim_prefix : std::string();
            // A fighter blocks it now, dodged or blocked (vt+0x4f8: its
            // block, heavy on a staggering one, then a counter). Others
            // warned as the swing began are dodging or blocking already;
            // not warned, they play it now (OpenBL's).
            std::string played;
            if (ming || tentacle) {
            } else if (npc_combat_.blocked(*simulation_, npc_actions_, id, player.feet(), reaction, fight_clock_)) {
                played = "its block";
            } else if (!warned) {
                played = npc_actions_.react(*simulation_, id, player.feet(), reaction, reactions, weapon, false,
                                            raw_attack, fight_clock_, melee_rng_);
            }
            std::cout << ", " << kReactions[static_cast<int>(reaction)] << (played.empty() ? "" : " (" + played + ")");
            const sim::AttackerReaction recoil = sim::attacker_reaction(me->rules().health, roll.margin());
            if (recoil != sim::AttackerReaction::Hit && !fighter_.current()->blocked.empty()) {
                if (const game::MeleeAttack* r = melee_moves_.recoil(fighter_.current()->blocked)) {
                    fighter_.recoil(*r, player_clock_);
                    std::cout << "; recoiling (" << r->label << ")";
                }
            }
            std::cout << "\n";
            show_impact(blow_hit, wielded_, sim::ImpactOutcome::Soak);
            return;
        }
        float points = sim::melee_damage(*victim, roll, melee_weapon_.damage);
        // A swing that broke Obfuscate's cover: its level's stealth attack
        // bonus (MeleeHit, vampire.dll 0x10257eba; docs/scripting/perception.md#obfuscate).
        if (simulation_->perception().take_stealth_attack()) {
            const float scale = sim::stealth_attack_scale(me->rules().health, me->current("Active_Obfuscate"));
            points *= scale;
            std::cout << "; from Obfuscate's cover, x" << scale;
        }
        // (Dice from a melee weapon, its swing's trace meeting the box, no
        // hitbox: hit group 0.)
        const bool bleeds = bleeding_size(id) > 0.0f;
        const bool killed = simulation_->hurt_npc(id, points, melee_weapon_.damage.bits, player.id(),
                                                  {true, true, 0, blow_hit.point});
        if (killed && bleeds && points >= 1.0f) {
            blood_on(player.id(), id, BloodOn::Blow,
                     wielded_.find("fists") != std::string::npos || wielded_.find("claws") != std::string::npos);
        }
        criminal_attack(wielded_);
        if (!killed && !zombie && !headclaw && !npc_combat_.armed(*simulation_, id)) {
            npc_reactions_.struck(*simulation_, npc_actions_, id, fight_clock_);
        }
        show_impact(blow_hit, wielded_, points > 0 ? sim::ImpactOutcome::Crit : sim::ImpactOutcome::Soak);
        if (points >= 1.0f) {
            // Blood behind it, for a club's or a blade's (its Dmg dice).
            const formats::Vec3 o = e->position(), f = player.feet();
            bleed(at, unit({o[0] - f[0], o[1] - f[1], 0.0f}), melee_weapon_.damage.bits,
                  static_cast<float>(melee_weapon_.damage.dice), id);
        }
        if (const int potence = sim::potence_hit(*me, points, killed); potence > 0) {
            potence_blow(player, id, at, potence);
        }
        npc_combat_.interrupt(id);
        const std::string played =
            zombie ? std::string()
                   : npc_actions_.react(*simulation_, id, player.feet(), sim::DefenderReaction::Hit, reactions, {}, killed,
                                        raw_attack, fight_clock_, melee_rng_);
        if (headclaw && !played.empty()) {
            tzimisce_headclaw_.interrupt(id);
        }
        if (!played.empty()) {
            crouchers_.interrupt(id); // (A ghoul croucher's madness is over.)
        }
        if (killed && characters_ && simulation_->entity(id)->number("cantdropweapons") == 0) {
            characters_->set_weapon(static_cast<std::int32_t>(id), {}); // Dropped.
        }
        if (killed && !sim::werewolf_class(e->classname()) &&
            (!zombie || creation || ming || game::Zombies::ragdolls(*simulation_->entity(id)))) {
            // Limp from the next pose: thrown as a flying knockback throws
            // (docs/scripting/melee.md#reactions), else knocked back a little.
            const formats::Vec3 there = simulation_->entity(id)->position();
            float dx = there[0] - player.feet()[0], dy = there[1] - player.feet()[1];
            const float d = std::max(std::hypot(dx, dy), 1.0f);
            dx /= d;
            dy /= d;
            const bool flying = played.find("flying") != std::string::npos;
            const float t = raw_attack * 0.1f;
            const float out = flying ? 220.0f + 180.0f * t : 120.0f, up = flying ? 200.0f + 110.0f * t : 40.0f;
            dying_[id] = {dx * out, dy * out, up};
        }
        std::cout << ", " << static_cast<int>(points) << " damage, " << sim::hit_points(*victim) << " of "
                  << victim->current("Max_Health") << " left" << (killed ? ": dead" : "")
                  << (played.empty() ? "" : " (" + played + ")") << "\n";
        if (const sim::Entity* last = simulation_->entity(static_cast<sim::EntityId>(simulation_->entity_count() - 1));
            killed && last && last->classname().starts_with("item_") && !last->removed()) {
            const formats::Vec3 laid = last->position();
            std::cout << "  dropped " << last->classname() << " at " << laid[0] << " " << laid[1] << " " << laid[2] << "\n";
        }
    }
    // NPCs' weapons in their hands (docs/scripting/melee.md#weapons-in-hand):
    // their "additionalequipment" item's wield model, a woman's for models
    // under a "female" folder.
    // An entity's model changed in the simulation (a script's SetModel, a
    // loaded game's): its character or prop drawn with the new one, an NPC's
    // moves read from it.
    void apply_model(sim::EntityId id) {
        const sim::Entity* e = simulation_ ? simulation_->entity(id) : nullptr;
        if (!e) {
            return;
        }
        const std::string model(e->value("model"));
        if (characters_) {
            characters_->set_model(static_cast<std::int32_t>(id), model);
        }
        if (props_) {
            props_->set_entity_model(static_cast<std::int32_t>(id), model);
        }
        npc_combat_.refit(*simulation_, id);
    }
    void arm_npcs() {
        if (!characters_ || !simulation_ || !simulation_->rules()) {
            return;
        }
        wielders_.clear();
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            arm_npc(id);
        }
    }
    void arm_npc(sim::EntityId id) {
        if (!characters_ || !simulation_ || !simulation_->rules()) {
            return;
        }
        const auto& items = simulation_->rules()->item_defs;
        {
            const sim::Entity* e = simulation_->entity(id);
            if (!e || !sim::npc_character_class(e->classname())) {
                return;
            }
            const auto item = items.find(std::string(e->value("additionalequipment")));
            if (item == items.end() || !item->second.type.starts_with("weapon")) {
                return;
            }
            const std::string model = formats::normalize_game_path(e->value("model"));
            const bool woman = model.find("female") != std::string::npos;
            const std::string& wield = woman && !item->second.wield_model_f.empty() ? item->second.wield_model_f
                                                                                   : item->second.wield_model_m;
            if (!wield.empty() && !formats::normalize_game_path(wield).ends_with("w_null.mdl")) {
                characters_->set_weapon(static_cast<std::int32_t>(id), wield);
                holstered_.erase(id);
                if (std::find(wielders_.begin(), wielders_.end(), id) == wielders_.end()) {
                    wielders_.push_back(id);
                }
                // What it plays is its weapon's from now on (docs/ANIMATION.md#armed-npcs).
                if (const std::string suffix = game::NpcCombat::weapon_suffix(*simulation_->rules(), item->first);
                    !suffix.empty()) {
                    npc_actions_.arm(id, suffix);
                    // (Armed again, as after a holster: listed once.)
                    if (std::find(armed_npcs_.begin(), armed_npcs_.end(), id) == armed_npcs_.end()) {
                        armed_npcs_.push_back(id);
                    }
                }
            }
        }
    }
    // An NPC's state as the original's m_NPCState would have it, from the
    // pieces OpenBL keeps it in: its fight, its conversation, its script,
    // its fright, suspicion or alert, its obliviousness.
    sim::NpcState npc_state(sim::EntityId id) {
        using S = game::NpcReactions::State;
        const auto* npc = dynamic_cast<const sim::Npc*>(simulation_->entity(id));
        const sim::Character* c = simulation_->character(id);
        if (!npc || (c && sim::dead(*c)) || dying_.contains(id) || ragdolls_.contains(id) || places_.dying(id)) {
            return sim::NpcState::Dead;
        }
        if (npc_combat_.fighting(id)) {
            return sim::NpcState::Combat;
        }
        if (talking(id)) {
            return sim::NpcState::Dialog;
        }
        if (scripted_.possessed(id) || choreo_.held(id)) {
            return sim::NpcState::Script;
        }
        if (const S s = npc_reactions_.state(id); s == S::Fleeing) {
            return sim::NpcState::Fleeing;
        } else if (s == S::Cowering) {
            return sim::NpcState::Cowering;
        } else if (s == S::Suspicion) {
            return sim::NpcState::CriminalSuspicion;
        } else if (s != S::None) {
            return sim::NpcState::Alert;
        }
        return npc->oblivious() ? sim::NpcState::Oblivious : sim::NpcState::Idle;
    }
    // Its weapon out or put away as vampire.dll's 0x102ae310 has it
    // (game::npc_weapon_away; docs/scripting/interesting_places.md#the-weapon-put-away).
    // Put away (Holster, 0x10253ca0) it is hidden, and what the NPC plays is
    // no longer its weapon's (Weapon_TranslateActivity skips a hidden
    // weapon, 0x10327f91); drawn (Deploy, 0x10253c50) it is shown again.
    void check_weapon(sim::EntityId id) {
        game::NpcWeaponFacts f;
        f.enemy = npc_combat_.fighting(id);
        f.place_holsters = places_.holster_place(*simulation_, id);
        f.state = npc_state(id);
        f.player_known = simulation_->player() != nullptr;
        f.hates_player = npc_combat_.hates_player(*simulation_, id);
        if (f.state == sim::NpcState::Dead) {
            return;
        }
        if (game::npc_weapon_away(f)) {
            holster_weapon(id);
        } else {
            draw_weapon(id);
        }
    }
    void holster_weapon(sim::EntityId id) {
        if (holstered_.contains(id) || !characters_) {
            return;
        }
        holstered_.insert(id);
        characters_->set_weapon(static_cast<std::int32_t>(id), "");
        npc_actions_.arm(id, "");
        std::cout << "weapon: " << simulation_->entity(id)->targetname() << " puts it away\n";
        // Its weapon's put_away_npc (0x13): no shipped weapon has one.
        if (const sim::Entity* e = simulation_->entity(id)) {
            sim::play_item_sound(*simulation_, e->value("additionalequipment"), "put_away_npc", id);
        }
    }
    void draw_weapon(sim::EntityId id) {
        if (!holstered_.contains(id)) {
            return;
        }
        arm_npc(id); // (Takes it off holstered_.)
        std::cout << "weapon: " << simulation_->entity(id)->targetname() << " draws it\n";
        // Its weapon's deploy_npc (0xf): no shipped weapon has one.
        if (const sim::Entity* e = simulation_->entity(id)) {
            sim::play_item_sound(*simulation_, e->value("additionalequipment"), "deploy_npc", id);
        }
    }
    // A map's prop_ragdoll: its ragdoll from its placed pose, at rest
    // (CRagdollProp's Spawn).
    void start_prop_ragdoll(sim::EntityId id) {
        const sim::Entity* e = simulation_->entity(id);
        if (!e || !characters_) {
            return;
        }
        const std::string model = formats::normalize_game_path(std::string(e->value("model")));
        std::string phy = model;
        if (phy.size() > 4) {
            phy.replace(phy.size() - 4, 4, ".phy");
        }
        const auto mdl_data = gfs_.read(model);
        const auto phy_data = gfs_.read(phy);
        if (!mdl_data || !phy_data) {
            return;
        }
        try {
            const formats::MdlFile mdl = formats::parse_mdl(*mdl_data);
            formats::Vec3 angles{};
            std::sscanf(std::string(e->value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
            if (auto r = game::Ragdoll::make(mdl, formats::parse_phy(*phy_data),
                                             game::Ragdoll::placed_pose(mdl, e->origin(), angles), {0, 0, 0})) {
                characters_->set_ragdoll(static_cast<std::int32_t>(id), r->pose());
                ragdolls_.insert_or_assign(id, std::move(*r));
            }
        } catch (const formats::FormatError&) {
        }
    }
    // Ragdolls (docs/scripting/melee.md#ragdolls): the dead, once the
    // renderer has their pose, fall limp.
    void update_ragdolls(float time) {
        const float dt = ragdoll_clock_ ? std::clamp(time - *ragdoll_clock_, 0.0f, 0.05f) : 0.0f;
        ragdoll_clock_ = time;
        const sim::Player* player = simulation_->player();
        // The player's body is the renderer's kPlayerBody, its model the body's.
        const auto drawn = [&](sim::EntityId id) {
            return player && id == player->id() ? render::CharacterRenderer::kPlayerBody : static_cast<std::int32_t>(id);
        };
        // Deaths none of the viewer's code has shown (a script's TakeDamage,
        // as hw_netcafe_1's bob_kill_razor ends on Razor; a trigger_hurt's, a
        // blast's, a thrown prop's): limp where they stand, as the original's
        // death schedule makes every NPC a client ragdoll, whatever killed it
        // (docs/scripting/melee.md#ragdolls). Those whose own code plays
        // their deaths are left to it: the zombies (game::Zombies), the
        // werewolf, Ming Xiao and her tentacles; and a rat drained in the
        // player's hand, which falls once the release lets it go
        // (FeedAnimation::take_drained).
        for (const sim::EntityId id : simulation_->take_deaths()) {
            note_bleeding(id, time, false);
            const sim::Entity* e = simulation_->entity(id);
            const auto* fading = dynamic_cast<const sim::Npc*>(e);
            if (!e || e->removed() || dying_.contains(id) || ragdolls_.contains(id) ||
                (feed_animation_.victim() == id && feed_animation_.rat()) ||
                (fading && fading->corpse_fade_start() >= 0) || // Blown apart: frozen as it was (World::die).
                sim::zombie_class(e->classname()) || sim::werewolf_class(e->classname()) ||
                sim::ming_xiao_class(e->classname()) || sim::ming_xiao_tentacle_class(e->classname())) {
                continue;
            }
            if (e->number("cantdropweapons") == 0) {
                characters_->set_weapon(static_cast<std::int32_t>(id), {}); // Dropped.
            }
            dying_[id] = {0.0f, 0.0f, 0.0f};
        }
        for (auto it = dying_.begin(); it != dying_.end();) {
            const bool mine = player && it->first == player->id();
            const auto pose = characters_->bone_pose(drawn(it->first));
            const sim::Entity* e = simulation_->entity(it->first);
            if (e && !mine && ((sim::zombie_class(e->classname()) && !game::Zombies::ragdolls(*e)) ||
                               sim::werewolf_class(e->classname()))) {
                it = dying_.erase(it); // It plays its death, or was blown apart (game::Zombies).
                continue;
            }
            if (!pose || (!e && !mine)) {
                ++it;
                continue;
            }
            const std::string model = formats::normalize_game_path(mine ? body_model_ : std::string(e->value("model")));
            std::string phy = model;
            if (phy.size() > 4) {
                phy.replace(phy.size() - 4, 4, ".phy");
            }
            const auto mdl_data = gfs_.read(model);
            const auto phy_data = gfs_.read(phy);
            if (mdl_data && phy_data) {
                try {
                    if (auto r = game::Ragdoll::make(formats::parse_mdl(*mdl_data), formats::parse_phy(*phy_data), *pose,
                                                     it->second)) {
                        if (!mine) {
                            npc_actions_.stop(*simulation_, it->first);
                        }
                        ragdolls_.insert_or_assign(it->first, std::move(*r));
                    }
                } catch (const formats::FormatError&) {
                }
            }
            it = dying_.erase(it);
        }
        // The bodies the first Tzimisce creations carry, held to their hands
        // (docs/scripting/tzimisce.md#bodies); any other let go.
        std::set<sim::EntityId> carried;
        for (const game::Tzimisce::Carry& carry : tzimisce_.carries()) {
            const auto r = ragdolls_.find(carry.body);
            const auto hand = r == ragdolls_.end()
                                  ? std::nullopt
                                  : characters_->bone_position(static_cast<std::int32_t>(carry.creation),
                                                               game::Tzimisce::kHandBone);
            if (hand && r->second.hold(carry.bone, {(*hand)[0], (*hand)[1], (*hand)[2]})) {
                carried.insert(carry.body);
            }
        }
        for (auto& [id, ragdoll] : ragdolls_) {
            if (ragdoll.held() && !carried.contains(id)) {
                ragdoll.release();
            }
            if (ragdoll.asleep()) {
                continue;
            }
            ragdoll.step(*simulation_, dt, id);
            characters_->set_ragdoll(drawn(id), ragdoll.pose());
            if (sim::Entity* e = player && id == player->id() ? nullptr : simulation_->entity(id)) {
                e->place(*simulation_, ragdoll.centre(), e->yaw()); // Where it is drawn and seen from.
            }
        }
    }
    // OpenBL's lasting blood (docs/RENDERING.md#lasting-blood): the dead
    // who bleed, waiting to lie still; then the pools spreading under them.
    struct Bleeder {
        float died = 0;
        float size = 0;
        bool whole = false; // A loaded game's dead: their pools spread already.
    };
    // `id` has died: a pool to come under it if it bleeds. Not the drained
    // (their blood is gone: the pool shrinks with what is left), the burnt
    // to ash or burning, the blown apart, the player, nor those whose own
    // code plays their deaths (zombies crumble, the werewolf, Ming Xiao and
    // her tentacles, a gargoyle of stone).
    void note_bleeding(sim::EntityId id, float time, bool whole) {
        if (const float size = bleeding_size(id); size > 0.0f) {
            bleeders_[id] = {time, size, whole};
        }
    }
    // The pool `id` leaves dead (game::blood_pool_size); 0 if it does not bleed.
    float bleeding_size(sim::EntityId id) const {
        const sim::Entity* e = simulation_ ? simulation_->entity(id) : nullptr;
        const sim::Player* player = simulation_ ? simulation_->player() : nullptr;
        const sim::Character* c = e ? simulation_->character(id) : nullptr;
        if (!e || !c || e->removed() || (player && id == player->id()) || c->burning_death ||
            simulation_->npc_on_fire(id) || sim::zombie_class(e->classname()) ||
            sim::werewolf_class(e->classname()) || sim::ming_xiao_class(e->classname()) ||
            sim::ming_xiao_tentacle_class(e->classname()) || formats::iequals(e->classname(), "npc_VGargoyle")) {
            return 0.0f;
        }
        if (const auto* npc = dynamic_cast<const sim::Npc*>(e); npc && npc->corpse_fade_start() >= 0) {
            return 0.0f; // Blown apart.
        }
        const int most = c->current("BloodPool_Max");
        return most > 0 ? game::blood_pool_size(e->classname(), static_cast<float>(c->current("BloodPool")) / most)
                        : 0.0f;
    }
    bool lasting_blood_on() const {
        return options_ && options_->lasting_blood && options_->combat_effects;
    }
    // OpenBL's lasting blood on the living (docs/RENDERING.md#lasting-blood):
    // `attacker`, who has fed on `victim` (its blood about the mouth,
    // running down the chin) or killed it with a blow (on the hand that
    // struck, both bare fists, and spattered on the chest): the game's own
    // blood decals for models, made smaller, under one mark (game::BloodMarks).
    enum class BloodOn { Mouth, Blow };
    void blood_on(sim::EntityId attacker, sim::EntityId victim, BloodOn on, bool fists) {
        const sim::Entity* a = simulation_ ? simulation_->entity(attacker) : nullptr;
        const sim::Entity* v = simulation_ ? simulation_->entity(victim) : nullptr;
        if (!characters_ || !lasting_blood_on() || !a || !v) {
            return;
        }
        const sim::Player* player = simulation_->player();
        const std::int32_t drawn = player && attacker == player->id() ? render::CharacterRenderer::kPlayerBody
                                                                       : static_cast<std::int32_t>(attacker);
        // Facing the victim.
        formats::Vec3 f{v->position()[0] - a->position()[0], v->position()[1] - a->position()[1], 0.0f};
        const float d = std::hypot(f[0], f[1]);
        if (d < 1.0f) {
            f = {std::cos(glm::radians(a->yaw())), std::sin(glm::radians(a->yaw())), 0.0f};
        } else {
            f = {f[0] / d, f[1] / d, 0.0f};
        }
        const std::uint64_t key = blood_marks_.mark(drawn, fight_clock_);
        int placed = 0;
        // From a point before the bone (outside the body), onto the surface nearest it.
        const auto put = [&](std::string_view bone, float ahead, float up, const char* material, float scale) {
            if (const auto b = characters_->bone_position(drawn, bone)) {
                const formats::Vec3 at{(*b)[0] + f[0] * ahead, (*b)[1] + f[1] * ahead, (*b)[2] + up};
                placed += characters_->add_decal(drawn, material, at, scale, key) ? 1 : 0;
            }
        };
        if (on == BloodOn::Mouth) {
            put("Bip01 Head", 6.0f, 1.0f, "decals/stains/blooddripa_model", 0.22f);
        } else {
            put("Bip01 R Hand", 4.0f, 1.0f, "decals/stains/bloodc_model", 0.2f);
            if (fists) {
                put("Bip01 L Hand", 4.0f, 1.0f, "decals/stains/bloodd_model", 0.2f);
            }
            put("Bip01 Spine2", 9.0f, 0.0f, "decals/stains/blooda_model", 0.35f);
        }
        std::cout << "lasting blood: " << (on == BloodOn::Mouth ? "mouth" : "blow") << " of " << attacker << ", "
                  << placed << " placed\n";
    }
    // Pool `variant`'s material (game::blood_pool_texels), made the first
    // time: lit by the lightmap, translucent, with a faint wet sheen of the
    // cube map nearest each pool (WorldRenderer::set_pool).
    const render::RenderMaterial& blood_pool_material(int variant) {
        constexpr std::uint32_t kTexels = 256;
        const int v = ((variant % game::kBloodPoolVariants) + game::kBloodPoolVariants) % game::kBloodPoolVariants;
        if (blood_materials_of_ != materials_.get()) {
            blood_materials_of_ = materials_.get(); // Another map's.
            blood_materials_.fill(nullptr);
        }
        if (const render::RenderMaterial* made = blood_materials_[static_cast<std::size_t>(v)]) {
            return *made;
        }
        render::RenderMaterial m;
        m.shader = "lightmappedgeneric";
        m.translucent = true;
        m.decal = true;
        m.envmap = materials_->black_cube();
        render::MaterialParams params;
        params.envmap_tint = {0.32f, 0.27f, 0.27f, 0.0f}; // Encoded, as a .vmt's.
        const render::RenderMaterial& made = materials_->add_own_material(
            "openbl/blood_pool_" + std::to_string(v), std::move(m), kTexels, kTexels,
            game::blood_pool_texels(kTexels, static_cast<std::uint32_t>(v)), params);
        blood_materials_[static_cast<std::size_t>(v)] = &made;
        return made;
    }
    void update_blood_pools(float time) {
        if (characters_) {
            for (const game::BloodMarks::Change& c :
                 lasting_blood_on() ? blood_marks_.update(fight_clock_,
                                                          [this](std::int32_t e) { return characters_->skin_wetness(e); })
                                    : std::vector<game::BloodMarks::Change>{}) {
                characters_->set_decal_opacity(c.key, c.opacity);
            }
            if (!lasting_blood_on()) {
                for (const std::uint64_t key : blood_marks_.clear()) {
                    characters_->set_decal_opacity(key, 0.0f);
                }
            }
        }
        const bool on = lasting_blood_on() && world_ && materials_;
        if (!on) {
            for (const std::uint64_t key : blood_pools_.clear()) {
                if (world_) {
                    world_->remove_pool(key);
                }
            }
            bleeders_.clear();
            return;
        }
        // A pool starts once its body lies still (its ragdoll asleep, or
        // none to come), on the floor under it.
        for (auto it = bleeders_.begin(); it != bleeders_.end();) {
            const sim::EntityId id = it->first;
            Bleeder& b = it->second;
            if (b.whole && b.died <= 0.0f) {
                b.died = time; // Counted from the first frame of the game loaded.
            }
            const sim::Entity* e = simulation_->entity(id);
            if (!e || e->removed() || b.died > time) {
                it = bleeders_.erase(it);
                continue;
            }
            const auto r = ragdolls_.find(id);
            const bool still = (r != ragdolls_.end() && r->second.asleep()) ||
                               (r == ragdolls_.end() && !dying_.contains(id) && time - b.died > 1.5f) ||
                               time - b.died > 6.0f;
            if (!still) {
                ++it;
                continue;
            }
            // Under its torso (between pelvis and chest) as it is drawn, else where it stands.
            formats::Vec3 o = e->origin();
            if (characters_) {
                const auto pelvis = characters_->bone_position(static_cast<std::int32_t>(id), "Bip01 Pelvis");
                const auto chest = characters_->bone_position(static_cast<std::int32_t>(id), "Bip01 Spine2");
                if (pelvis && chest) {
                    for (int k = 0; k < 3; ++k) {
                        o[k] = ((*pelvis)[k] + (*chest)[k]) * 0.5f;
                    }
                }
            }
            const sim::Trace t = simulation_->trace({o[0], o[1], o[2] + 8.0f}, {o[0], o[1], o[2] - 72.0f}, {0, 0, 0},
                                                    {0, 0, 0}, sim::contents::Solid, id);
            if (!t.start_solid && t.fraction < 1.0f && t.entity <= 0 && t.normal[2] > 0.7f) {
                if (b.whole) {
                    blood_pools_.bleed_whole(static_cast<std::int32_t>(id), t.end, b.size, time);
                } else {
                    blood_pools_.bleed(static_cast<std::int32_t>(id), t.end, b.size, time);
                }
            }
            it = bleeders_.erase(it);
        }
        const auto present = [this](std::int32_t body) {
            const sim::Entity* e = simulation_->entity(static_cast<sim::EntityId>(body));
            return e && !e->removed() && !e->hidden();
        };
        for (const game::BloodPools::Change& c : blood_pools_.update(time, present)) {
            switch (c.kind) {
            case game::BloodPools::Change::Kind::Place:
                world_->set_pool(c.key, blood_pool_material(c.variant), c.at, c.size, c.opacity,
                                 materials_->nearest_cubemap(c.at));
                break;
            case game::BloodPools::Change::Kind::Fade:
                world_->set_pool_opacity(c.key, c.opacity);
                break;
            case game::BloodPools::Change::Kind::Remove:
                world_->remove_pool(c.key);
                break;
            }
        }
    }
    // Particle effects on characters: the player's active disciplines'
    // (stats.txt's Particle actions, while their level holds) and a Potence
    // blow's on its victim for some seconds (docs/scripting/disciplines.md#particles).
    struct CharacterEffect {
        std::size_t index = 0;   // In particles_.
        std::int32_t entity = 0; // The character renderer's: an NPC's entity, or kPlayerBody.
        std::string bone;        // Empty: `offset` from the entity's place.
        bool tree = false;       // Its particles start along the body's hitbox skeleton (attach type Tree).
        // Drawn in the view: its children start at the middle of the screen
        // (ScreenCenter) or along its edges (ScreenBorder).
        enum class Screen { No, Center, Border, BottomAndSides } screen = Screen::No;
        formats::Vec3 offset{};
        float until = -1;        // Scene time it ends; negative: while its discipline holds.
        std::optional<std::array<float, 3>> fixed; // Placed once, here (a muzzle flash), not following the entity.
        // In flight (a power's projectile): from `from` to its target's
        // chest (the player's eyes) between these scene times.
        struct Flight {
            formats::Vec3 from{};
            sim::EntityId target = sim::kNoEntity;
            float start = 0, end = 0;
            bool dies_on_hit = false; // DisciplineFlight::particle_dies_on_hit.
            std::uint32_t serial = 0; // DisciplineFlight::serial.
        };
        std::optional<Flight> flight;
        // With a bone, how it is placed: at the bone (OpenBL's, for
        // animation events and blows), or as client.dll's C_EnvParticle
        // places attach types Bone (the centre of the bone's hitbox) and
        // HitBox (along its hitboxes); Origin: the entity's place, the
        // player's eyes (attach type Origin, 0x100b19a0: the origin plus
        // the player's view offset).
        // Held: a bone of the model in its hands (a gun's "flash": the
        // tutorial's muzzle flash, on the gun its gunman holds).
        // Attachment: the model attachment named `bone` (attach types
        // Attachment and ModelAttachmentNoFollow, client.dll 0x100b0540
        // taking it from the followed entity's model every frame) of the
        // character's model, or of a prop's or an item's (`entity` then a
        // map entity that is no character); HeldAttachment: of the model
        // in the character's hands (a torch's "particle").
        enum class Fit { BoneOrigin, Bone, HitBox, Origin, Held, Attachment, HeldAttachment } fit = Fit::BoneOrigin;
        // False (ModelAttachmentNoFollow): its children stay where they
        // start (SystemPlacement::children_follow).
        bool children_follow = true;
        // A discipline's: its rate, colour (and alpha) and size by its level
        // (CDisciplineParticle::Update, vampire.dll 0x100511e0).
        float rate = 1, colour = 1, size = 1;
        // Its rate falling from 1 to nothing between these scene times
        // (SetRateScale with a ramp time).
        std::optional<std::array<float, 2>> ramp;
        // A power's hit it lasts with (a disc_particle of its Effect_Tgt_Hit):
        // the hit's power and planned end, so its ending early (the victim
        // dead, the trance broken) ends it too.
        std::optional<std::pair<std::string, double>> hit;
    };
    std::map<std::string, CharacterEffect> discipline_effects_; // By discipline, value, definition and bone.
    bool obfuscate_was_on_ = false; // Active_Obfuscate above 0 when last looked at (its In and Out effects).
    // The options' Particles (particle_scale, 0.2..1): the disciplines' own
    // visuals' rates (CEnvParticle::SetRateScale, vampire.dll 0x100fb980,
    // scales those flagged at 0x4a1: the CDisciplineParticles made at
    // 0x10050e70, and the Manbat's screen effect).
    float particle_scale_ = 1.0f;
    render::LodView lod_view_; // Geometric Detail's LOD choice.
    bool combat_effects_ = true; // The options' Combat Effects.
    bool bump_option_ = true; // --no-bump not given.
    // Discipline effects that have ended: no longer emitting, their live
    // particles finishing, removed at `until` (TurnOff, then SUB_Remove in
    // 10 s: vampire.dll 0x1022f3db).
    std::vector<CharacterEffect> ending_effects_;
    // Those following an entity (World::attach_particle), by their key.
    struct AttachedEffect {
        std::size_t index = 0; // In particles_.
        sim::EntityId entity = sim::kNoEntity;
        std::array<float, 3> last{}; // Where it was placed last.
    };
    std::map<std::uint32_t, AttachedEffect> attached_effects_;
    std::map<sim::EntityId, std::pair<std::size_t, std::string>> steam_jets_; // env_steam: its effect, its keys.
    std::vector<CharacterEffect> timed_effects_;
    std::map<std::uint32_t, std::size_t> bullet_trails_; // Bullets in flight: their trail effects.
    std::map<std::uint32_t, std::size_t> ball_trails_;   // Energy balls in flight: theirs.
    std::map<sim::EntityId, CharacterEffect> charge_effects_; // The ball charging in a thrower's hand.
    std::map<sim::EntityId, std::vector<CharacterEffect>> andrei_glow_; // His charge in both hands.
    std::map<sim::EntityId, std::pair<std::string, CharacterEffect>> aura_effects_; // Auspex's, by character.
    // env_particles the scripts turn on (sim::EnvParticle; docs/PARTICLES.md#scripted-effects):
    // the start last seen and the effect running, by entity.
    struct ScriptedParticle {
        std::uint32_t seen = 0;
        std::optional<CharacterEffect> fx;
        bool stopping = false; // Turned off: its particles finishing.
        bool hidden = false;   // Its entity hidden: running, undrawn.
    };
    std::map<sim::EntityId, ScriptedParticle> scripted_particles_;
    // The inspection glints on (update_inspection_glints), by the entity
    // glinting: its effect and which emitter runs it.
    struct InspectionGlintFx {
        std::size_t index = 0; // In particles_.
        bool insight = false;
        bool brush = false;
    };
    std::map<sim::EntityId, InspectionGlintFx> inspection_glints_;
    // Torches lit in characters' hands (update_torch_flames), by holder:
    // kPlayerBody or an NPC's entity.
    struct TorchFlame {
        CharacterEffect fx;
        sim::SoundId sound = 0;
        std::array<float, 3> last{}; // Where its attachment was last.
    };
    std::map<std::int32_t, TorchFlame> torch_flames_;
    std::optional<std::vector<std::string>> torch_models_; // item_w_torch's wield models.
    // The view as this frame draws it, for effects drawn in the view.
    std::optional<render::ParticleRenderer::ViewFrame> view_frame_;
    float view_aspect_ = 4.0f / 3.0f;
    game::ScreenShake shake_;
    // Dynamic lights (a Potence hit's flash; docs/RENDERING.md#dynamic-lights).
    render::DynamicLights dynamic_lights_;
    // A shot whose muzzle flash light the next frame makes (muzzle_light).
    struct MuzzleShot {
        std::int32_t model = 0; // Its character's entity number, or kViewModel, kPlayerBody.
        sim::EntityId shooter = sim::kNoEntity;
        std::string item;
    };
    std::vector<MuzzleShot> muzzle_shots_;
    std::vector<render::DynamicLight> frame_lights_;       // Alive this frame, lighting the world.
    std::vector<render::DynamicLight> frame_model_lights_; // And lighting the models.
    // The characters' animation events this frame (docs/formats/models.md#events):
    // particle emitters at their bones, ornaments in their hands, sounds.
    // The summoned creatures (docs/scripting/disciplines.md#the-summoned-creatures):
    // each copy drawn as a character of its model where it stands, playing
    // what its think picked, at its fade's alpha, tinted by its colour (the
    // bats' turn to red: render colour as an overlay multiplying the body).
    // A body whose copy is gone is hidden, its effects ended, and kept.
    void draw_copy_props(float time) {
        const auto& copies = discipline_victims_.copies().copies();
        for (CopyBody& b : copy_bodies_) {
            if (b.key == 0 || std::any_of(copies.begin(), copies.end(),
                                          [&](const game::CopyProps::Copy& c) { return c.key == b.key; })) {
                continue;
            }
            b.key = 0;
            b.victim = sim::kNoEntity;
            for (CharacterEffect& fx : timed_effects_) {
                if (fx.entity == b.id) {
                    fx.until = std::min(fx.until, time);
                }
            }
            render::EntityState hidden;
            hidden.hidden = true;
            characters_->set_entity_state(b.id, hidden);
        }
        for (const game::CopyProps::Copy& c : copies) {
            auto body = std::find_if(copy_bodies_.begin(), copy_bodies_.end(),
                                     [&](const CopyBody& b) { return b.key == c.key; });
            if (body == copy_bodies_.end()) {
                body = std::find_if(copy_bodies_.begin(), copy_bodies_.end(),
                                    [&](const CopyBody& b) { return b.key == 0 && b.model == c.model; });
            }
            if (body == copy_bodies_.end()) {
                const std::int32_t id = kCopyProps - static_cast<std::int32_t>(copy_bodies_.size());
                formats::BspEntity keys;
                keys["classname"] = "activity_copy_prop";
                keys["model"] = c.model;
                keys["origin"] = "0 0 0";
                keys["angles"] = "0 0 0";
                characters_->add_character(id, keys);
                copy_bodies_.push_back({id, c.model});
                body = std::prev(copy_bodies_.end());
            }
            body->key = c.key;
            body->victim = c.victim;
            render::EntityState state;
            const float yaw = glm::radians(c.yaw);
            const float cs = std::cos(yaw), sn = std::sin(yaw);
            state.transform = std::array<float, 12>{cs, -sn, 0.0f, c.position[0], sn, cs, 0.0f, c.position[1],
                                                    0.0f, 0.0f, 1.0f, c.position[2]};
            state.alpha = game::CopyProps::alpha(c, fight_clock_);
            state.hidden = state.alpha <= 0.0f;
            state.sequence = c.sequence;
            state.sequence_number = c.number;
            state.sequence_cycle = c.cycle;
            if (!c.looping && !c.sequence.empty()) {
                state.sequence_hold = 1.0f;
            }
            characters_->set_entity_state(body->id, state);
            const auto colour = game::CopyProps::colour(c, fight_clock_);
            if (colour != body->colour) {
                body->colour = colour;
                const bool white = colour == std::array<float, 3>{255, 255, 255};
                characters_->set_overlay(body->id, white ? std::nullopt
                                                         : std::optional<render::CharacterRenderer::Overlay>(
                                                               render::CharacterRenderer::Overlay{
                                                                   {colour[0] / 255.0f, colour[1] / 255.0f,
                                                                    colour[2] / 255.0f}}));
            }
        }
    }

    // The powers' projectiles' models (CDisciplineProjectile's
    // m_sProjectileModel, set as it spawns, 0x101ee51d, and drawn: Blood
    // Strike's and Blood Salvo's bolt, the beetle, the bats' return), each
    // where its flight is (DisciplineHits::flight_point), playing its first
    // sequence (StudioFrameAdvance each think, 0x101ee5bb). Its nose along
    // its way (OpenBL's: the original's angles are its first course's,
    // 0x101efa98, while it steers). Hidden once its flight is over; kept
    // for the next of its model.
    void draw_flight_models() {
        const auto& flights = simulation_->discipline_hits().flights();
        for (FlightBody& b : flight_bodies_) {
            if (b.serial != 0 && std::none_of(flights.begin(), flights.end(), [&](const sim::DisciplineFlight& f) {
                    return f.serial == b.serial;
                })) {
                b.serial = 0;
                render::EntityState hidden;
                hidden.hidden = true;
                characters_->set_entity_state(b.id, hidden);
            }
        }
        for (const sim::DisciplineFlight& f : flights) {
            if (f.model.empty() || unloadable_projectiles_.contains(f.model)) {
                continue;
            }
            const std::string model = formats::normalize_game_path(f.model);
            auto body = std::find_if(flight_bodies_.begin(), flight_bodies_.end(),
                                     [&](const FlightBody& b) { return b.serial == f.serial; });
            if (body == flight_bodies_.end()) {
                body = std::find_if(flight_bodies_.begin(), flight_bodies_.end(),
                                    [&](const FlightBody& b) { return b.serial == 0 && b.model == model; });
            }
            if (body == flight_bodies_.end()) {
                const std::int32_t id = kFlightModels - static_cast<std::int32_t>(flight_bodies_.size());
                formats::BspEntity keys;
                keys["classname"] = "vdisciplineprojectile";
                keys["model"] = model;
                keys["origin"] = "0 0 0";
                keys["angles"] = "0 0 0";
                characters_->add_character(id, keys);
                if (!characters_->posed(id)) { // (Not made: its model does not load.)
                    unloadable_projectiles_.insert(f.model);
                    continue;
                }
                flight_bodies_.push_back({id, model});
                body = std::prev(flight_bodies_.end());
            }
            body->serial = f.serial;
            const double now = simulation_->time();
            const formats::Vec3 at = sim::DisciplineHits::flight_point(*simulation_, f, now);
            const formats::Vec3 ahead = sim::DisciplineHits::flight_point(*simulation_, f, f.arrives);
            glm::vec3 fwd(ahead[0] - f.from[0], ahead[1] - f.from[1], ahead[2] - f.from[2]);
            fwd = glm::length(fwd) > 1e-3f ? glm::normalize(fwd) : glm::vec3(1, 0, 0);
            glm::vec3 left = glm::cross(glm::vec3(0, 0, 1), fwd);
            left = glm::length(left) > 1e-3f ? glm::normalize(left) : glm::vec3(0, 1, 0);
            const glm::vec3 up = glm::cross(fwd, left);
            render::EntityState state;
            state.transform = std::array<float, 12>{fwd.x, left.x, up.x, at[0], fwd.y, left.y, up.y, at[1],
                                                    fwd.z, left.z, up.z, at[2]};
            characters_->set_entity_state(body->id, state);
        }
    }

    void handle_anim_events(float time) {
        for (const render::CharacterRenderer::AnimEvent& ev : characters_->take_anim_events()) {
            const bool mine = ev.entity == render::CharacterRenderer::kPlayerBody;
            const bool view = ev.entity == render::CharacterRenderer::kViewModel;
            const sim::Player* p = simulation_->player();
            // A summoned creature's own events (its model's: the ravens' eyes
            // and trails, the wolf's mist, the bats' trails and sound): its
            // particles on its bones, its sounds from its victim.
            if (ev.entity <= kCopyProps) {
                const auto body = std::find_if(copy_bodies_.begin(), copy_bodies_.end(),
                                               [&](const CopyBody& b) { return b.id == ev.entity; });
                if (body == copy_bodies_.end() || body->key == 0) {
                    continue;
                }
                const auto mdl = npc_actions_.model(formats::normalize_game_path(body->model));
                const game::AnimEventAction a = game::anim_event_action(
                    ev.id, ev.options, mdl.get(), false, [&](const std::string& path) { return gfs_.exists(path); });
                if (a.kind == game::AnimEventAction::Kind::Particles) {
                    if (auto fx = start_effect(a.name, ev.entity, a.bone, false, {}, time + 10.0f)) {
                        timed_effects_.push_back(std::move(*fx));
                    }
                } else if (a.kind == game::AnimEventAction::Kind::Sound && simulation_->entity(body->victim)) {
                    simulation_->play_sound(body->victim, a.path);
                }
                continue;
            }
            const auto id = static_cast<sim::EntityId>(ev.entity);
            const sim::Entity* e = mine || view ? nullptr : simulation_->entity(id);
            if (!mine && !view && !e) {
                continue;
            }
            if (view) {
                // The first-person weapon's own events: its muzzle flash.
                const auto a = game::anim_event_action(ev.id, ev.options, nullptr, player_female_,
                                                       [](const std::string&) { return false; });
                if (a.kind == game::AnimEventAction::Kind::MuzzleFlash) {
                    muzzle_flash(ev.entity, readied_gun_, a, true, time);
                }
                if (const auto ej = game::ejection(ev.id, ev.options)) {
                    eject(*ej);
                }
                continue;
            }
            // The werewolf's own events (CNPC_VWerewolf::HandleAnimEvent,
            // 0x103d88e0): 2100 shakes the screen at its Bip01 (amplitude
            // 16, frequency 2, for 2 s, within 1500, in the air too); 2101
            // plays a sound by what it does; its footsteps (2050 to 2053)
            // are silent (werewolf_footstep_sounds 0); 2102 to 2109 nothing.
            if (e && sim::werewolf_class(e->classname()) && ev.id >= 2050 && ev.id <= 2109) {
                if (ev.id == 2100 && p) {
                    const auto bone = characters_->bone_position(ev.entity, "Bip01");
                    const formats::Vec3 at = bone ? formats::Vec3{(*bone)[0], (*bone)[1], (*bone)[2]} : e->position();
                    shake_.start({16.0f, 2.0f, 2.0f, 1500.0f}, at, p->eye(), fight_clock_);
                } else if (ev.id == 2101) {
                    if (const std::string sound = werewolf_.event_sound(*simulation_, id, melee_rng_); !sound.empty()) {
                        simulation_->play_sound(id, sound);
                    }
                }
                continue;
            }
            // 4020: a targeted power's callback (CBaseCombatCharacter::
            // HandleAnimEvent, 0x1032e330; docs/scripting/disciplines.md#callbacks):
            // Purge's victim vomiting takes its damage now.
            if (ev.id == 4020) {
                const sim::EntityId on = mine && p ? p->id() : id;
                if (const float dealt = simulation_->discipline_hits().callback(*simulation_, on, ev.options); dealt > 0) {
                    std::cout << "discipline: " << ev.options << " callback, " << dealt << " damage\n";
                }
                continue;
            }
            const std::string model = mine ? body_model_ : std::string(e->value("model"));
            const bool female = mine ? player_female_ : sim::npc_female(*simulation_, id);
            const auto mdl = npc_actions_.model(formats::normalize_game_path(model));
            const game::AnimEventAction a = game::anim_event_action(
                ev.id, ev.options, mdl.get(), female, [&](const std::string& path) { return gfs_.exists(path); });
            switch (a.kind) {
            case game::AnimEventAction::Kind::Particles:
                if (auto fx = start_effect(a.name, ev.entity, a.bone, false, {}, time + 10.0f)) {
                    timed_effects_.push_back(std::move(*fx));
                }
                break;
            case game::AnimEventAction::Kind::OrnamentOn:
                characters_->set_ornament(ev.entity, a.path);
                std::cout << "ornament: " << (e ? e->targetname() : std::string("player")) << " holds " << a.path
                          << " (" << ev.sequence << ")" << (gfs_.exists(a.path) ? "" : ": no such model") << "\n";
                break;
            case game::AnimEventAction::Kind::OrnamentOff:
                characters_->set_ornament(ev.entity, {});
                break;
            case game::AnimEventAction::Kind::Sound:
                simulation_->play_sound(mine && p ? p->id() : id, a.path);
                break;
            case game::AnimEventAction::Kind::MuzzleFlash:
                // An NPC's gun, or the player's in third person (its view
                // model's event does the flash when the view is first person).
                if (!mine) {
                    muzzle_flash(ev.entity, std::string(e->value("additionalequipment")), a, false, time);
                } else if (!view_model_) {
                    muzzle_flash(ev.entity, readied_gun_, a, false, time);
                }
                break;
            case game::AnimEventAction::Kind::WeaponFire:
                // A scripted gunman's shot (a fighter's are NpcCombat::shoot's,
                // its attack's event aside): from its gun's muzzle (attachment
                // "0"), straight ahead the way it faces (OpenBL's: the
                // original's weapon aims at its enemy; these have none).
                if (!mine && e && !npc_combat_.fighting(id) &&
                    !sim::tzimisce_headclaw_class(e->classname()) && !sim::ming_xiao_class(e->classname())) {
                    const auto muzzle = characters_->attachment_position(ev.entity, "0", true);
                    const formats::Vec3 at = muzzle ? formats::Vec3{(*muzzle)[0], (*muzzle)[1], (*muzzle)[2]}
                                                    : formats::Vec3{e->position()[0], e->position()[1], e->position()[2] + 56.0f};
                    const float yaw = glm::radians(e->yaw());
                    npc_combat_.stray_shot(*simulation_, id, at, {std::cos(yaw), std::sin(yaw), 0.0f});
                    std::cout << "shot: " << e->targetname() << " fires (" << ev.sequence << ")\n";
                }
                break;
            case game::AnimEventAction::Kind::None:
                break;
            }
        }
    }
    // A shot's flash (docs/formats/models.md#animation): the item's
    // muzzleflash_particle (viewmuzzleflash_particle in first person), else
    // MuzzleFlash_Emitter, at the weapon's attachment, and its smoke when the
    // event asks; each a second.
    // Shells and clips out of the first-person weapon (docs/formats/models.md#shells-and-clips;
    // CTempEnts::EjectBrass, 0x1003ca30): from its attachment (its origin if
    // it has none), along the attachment's forward at 150 to 200 units a
    // second plus the player's own speed, a shell scattered by up to 64
    // across and 64 up; turning up to 256 degrees a second about each axis;
    // falling, striking the world with its sound; gone after 5 to 6 s. A
    // shell starts turned as the view is, a clip as the attachment.
    // *OpenBL's:* every event throws (the original's first-person guard,
    // 0x100ab53d, lets almost none through: a slip); the bounce is the
    // point gibs' (half the speed into the surface back, friction on the ground).
    void eject(const game::Ejection& ej) {
        const sim::Player* p = simulation_->player();
        // CTempEnts::EjectBrass is gated on Combat Effects (client.dll 0x1003ca5d).
        if (!characters_ || !p || !combat_effects_) {
            return;
        }
        render::CharacterRenderer::AttachmentFrame f;
        if (const auto at = characters_->attachment_frame(render::CharacterRenderer::kViewModel, ej.attachment)) {
            f = *at;
        } else {
            // "weapon does not have attachment for shell/clip ejection!": the eyes, along the view.
            const formats::Vec3 eye = p->eye();
            const float yaw = p->facing() / 57.29577951f;
            f.origin = {eye[0], eye[1], eye[2]};
            f.forward = {std::cos(yaw), std::sin(yaw), 0.0f};
        }
        const float fl = std::max(std::sqrt(f.forward[0] * f.forward[0] + f.forward[1] * f.forward[1] +
                                            f.forward[2] * f.forward[2]),
                                  1e-3f);
        auto uniform = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(melee_rng_); };
        const std::string model = game::ejection_model(ej.type);
        for (int i = 0; i < ej.count; ++i) {
            const float speed = uniform(150.0f, 200.0f);
            formats::Vec3 v{f.forward[0] / fl * speed, f.forward[1] / fl * speed, f.forward[2] / fl * speed};
            const formats::Vec3& own = p->velocity();
            for (int k = 0; k < 3; ++k) {
                v[k] += own[k];
            }
            if (!ej.clip()) {
                v[0] += uniform(-64.0f, 64.0f);
                v[1] += uniform(-64.0f, 64.0f);
                v[2] += uniform(0.0f, 64.0f);
            }
            const formats::Vec3 spin{uniform(-256.0f, 255.0f), uniform(-256.0f, 255.0f), uniform(-256.0f, 255.0f)};
            const sim::EntityId gib = sim::throw_point_gib(*simulation_, model, {f.origin[0], f.origin[1], f.origin[2]},
                                                           v, spin, 5.0f + uniform(0.0f, 1.0f));
            sim::set_gib_sounds(*simulation_, gib, game::ejection_sounds(ej.type), game::ejection_volume(ej.type));
        }
    }
    void muzzle_flash(std::int32_t entity, const std::string& item, const game::AnimEventAction& a, bool view,
                      float time) {
        if (!particles_ || !characters_ || !simulation_->rules()) {
            return;
        }
        const auto& items = simulation_->rules()->item_defs;
        const auto def = items.find(item);
        std::string flash = def != items.end() ? (view ? def->second.view_muzzle_flash : def->second.muzzle_flash) : "";
        const std::string smoke = def != items.end() ? (view ? def->second.view_muzzle_smoke : def->second.muzzle_smoke) : "";
        if (flash.empty()) {
            flash = "MuzzleFlash_Emitter";
        }
        auto at = characters_->attachment_position(entity, a.attachment, !view);
        if (!at) {
            at = characters_->attachment_position(entity, "0", !view);
        }
        if (!at) {
            std::cout << "muzzle flash: no attachment " << a.attachment << " on " << item << "\n";
            return;
        }
        std::cout << "muzzle flash: " << flash << (a.smoke && !smoke.empty() ? " + " + smoke : "") << " at " << (*at)[0]
                  << " " << (*at)[1] << " " << (*at)[2] << "\n";
        for (const std::string& name : {flash, a.smoke ? smoke : std::string()}) {
            if (name.empty()) {
                continue;
            }
            if (const auto index = particles_->add(name, {(*at)[0], (*at)[1], (*at)[2]})) {
                timed_effects_.push_back(CharacterEffect{*index, entity, {}, false, CharacterEffect::Screen::No,
                                                         {0, 0, 0}, time + 1.0f});
                timed_effects_.back().fixed = *at;
            }
        }
    }
    // A shot's light (C_BaseAnimating::DoAnimationEvents, client.dll
    // 0x100933d1): the weapon's fire marks its owner EF_MUZZLEFLASH unless its
    // muzzleflash_particle is given empty (vampire.dll 0x10238890: the
    // crossbows', the throwing star's), and the owner's model (the player's
    // view model in first person, 0x100a74d0) makes a dynamic light at its
    // first attachment: 255, 192, 64, exponent 10, radius 100 losing 2000 a
    // second, for 0.05 s, one a shooter. None without Combat Effects
    // (0x100933df) or an attachment. A character's first attachment is its
    // mouth, so an NPC's flash lights from its head, as the original's does.
    void muzzle_light(const MuzzleShot& shot, float time) {
        if (!combat_effects_ || !characters_ || !simulation_->rules()) {
            return;
        }
        const auto& items = simulation_->rules()->item_defs;
        if (const auto def = items.find(shot.item); def != items.end() && def->second.no_muzzle_flash) {
            return;
        }
        if (const auto at = characters_->attachment_frame(shot.model, std::size_t{1})) {
            dynamic_lights_.add(at->origin, 255, 192, 64, 10, 100.0f, 0.05f, 2000.0f, time,
                                render::kMuzzleFlashLightKey + static_cast<int>(shot.shooter));
            std::cout << "muzzle light: " << shot.item << " at " << at->origin[0] << " " << at->origin[1] << " "
                      << at->origin[2] << "\n";
        }
    }
    std::optional<CharacterEffect> start_effect(const std::string& definition, std::int32_t entity, std::string bone,
                                                bool tree, const formats::Vec3& offset, float until,
                                                CharacterEffect::Screen screen = CharacterEffect::Screen::No,
                                                CharacterEffect::Fit fit = CharacterEffect::Fit::BoneOrigin) {
        if (!particles_) {
            return std::nullopt;
        }
        const auto index = particles_->add(definition, {0, 0, 0});
        if (!index) {
            return std::nullopt;
        }
        CharacterEffect fx{*index, entity, std::move(bone), tree, screen, offset, until};
        fx.fit = fit;
        place_effect(fx);
        return fx;
    }
    void place_effect(const CharacterEffect& fx) {
        if (fx.fixed) {
            return;
        }
        particles::SystemPlacement placement;
        placement.rate_scale = fx.rate;
        placement.color_scale = fx.colour;
        placement.mask_scale = fx.colour;
        placement.size_scale = fx.size;
        if (fx.screen != CharacterEffect::Screen::No) {
            // client.dll (0x100af150, by attach type): in the view model's
            // space, its children starting two of its near distances (1)
            // ahead (ScreenCenter, 0x100b28d0), or 1.5 ahead along the
            // screen's edges (ScreenBorder, 0x100b25e0; OpenBL spreads them
            // evenly round the view model's frame).
            if (fx.screen == CharacterEffect::Screen::Center) {
                placement.segments = {{{{2, 0, 0}, {2, 0, 0}}}};
            } else if (fx.screen == CharacterEffect::Screen::BottomAndSides) {
                // ScreenBottomAndSides (7, 0x100b2740): OpenBL's, the
                // border's frame without its top.
                const float d = 1.5f, t = std::tan(glm::radians(27.0f));
                const float w = d * t * view_aspect_ * 0.75f, h = d * t * 0.75f;
                const particles::Vec3 a{d, w, h}, b{d, -w, h}, c{d, -w, -h}, e{d, w, -h};
                placement.segments = {{{b, c}}, {{c, e}}, {{e, a}}};
            } else {
                const float d = 1.5f, t = std::tan(glm::radians(27.0f));
                const float w = d * t * view_aspect_ * 0.75f, h = d * t * 0.75f;
                const particles::Vec3 a{d, w, h}, b{d, -w, h}, c{d, -w, -h}, e{d, w, -h};
                placement.segments = {{{a, b}}, {{b, c}}, {{c, e}}, {{e, a}}};
            }
            particles_->place(fx.index, {0, 0, 0}, placement);
            particles_->set_view_frame(fx.index, view_frame_);
            return;
        }
        std::optional<std::array<float, 3>> at;
        if (fx.tree && characters_) {
            // Over the whole hitbox skeleton, whatever bone is named (the
            // tree's attach point is -1).
            const auto segments = characters_->hitbox_tree(fx.entity);
            if (!segments.empty()) {
                at = segments.front()[0];
                placement.segments.assign(segments.begin(), segments.end());
            }
        } else if (fx.fit == CharacterEffect::Fit::HitBox && characters_) {
            // None on the bone (Protean's "Bip01 Footsteps", a bone the
            // models lack): the entity's place.
            const auto segments = characters_->hitbox_axes(fx.entity, fx.bone);
            if (!segments.empty()) {
                at = segments.front()[0];
                placement.segments.assign(segments.begin(), segments.end());
            }
        } else if (fx.fit == CharacterEffect::Fit::Bone && characters_) {
            at = characters_->hitbox_point(fx.entity, fx.bone);
        } else if (fx.fit == CharacterEffect::Fit::Held && characters_) {
            at = characters_->held_bone_position(fx.entity, fx.bone);
        } else if (fx.fit == CharacterEffect::Fit::Attachment || fx.fit == CharacterEffect::Fit::HeldAttachment) {
            // Where the attachment is and its axes (forward, left, up), as
            // the callbacks give them (0x100b13d0); none: the entity's place.
            const auto unit = [](const std::array<float, 3>& v) {
                const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                return n > 0 ? particles::Vec3{v[0] / n, v[1] / n, v[2] / n} : particles::Vec3{0, 0, 0};
            };
            const bool weapon = fx.fit == CharacterEffect::Fit::HeldAttachment;
            if (const auto f = characters_ ? characters_->attachment_frame(fx.entity, fx.bone, weapon) : std::nullopt) {
                at = f->origin;
                placement.axes = {{unit(f->forward), unit(f->left), unit(f->up)}};
            } else if (!weapon && fx.entity >= 0) {
                if (const auto w = simulation_->attachment_frame(static_cast<sim::EntityId>(fx.entity), fx.bone)) {
                    at = std::array<float, 3>{w->origin[0], w->origin[1], w->origin[2]};
                    placement.axes = {{unit(w->axes[0]), unit(w->axes[1]), unit(w->axes[2])}};
                }
            }
            placement.children_follow = fx.children_follow;
        } else if (fx.fit == CharacterEffect::Fit::Origin && fx.entity == render::CharacterRenderer::kPlayerBody &&
                   simulation_->player()) {
            const formats::Vec3 eye = simulation_->player()->eye();
            at = std::array<float, 3>{eye[0], eye[1], eye[2]};
        } else if (!fx.bone.empty() && characters_) {
            if ((at = characters_->bone_position(fx.entity, fx.bone))) {
                for (int i = 0; i < 3; ++i) {
                    (*at)[i] += fx.offset[i];
                }
            }
        }
        if (!at) {
            // Its place: the player's feet, or the NPC's.
            formats::Vec3 base{};
            if (fx.entity == render::CharacterRenderer::kPlayerBody) {
                if (!simulation_->player()) {
                    return;
                }
                base = simulation_->player()->feet();
            } else if (const sim::Entity* e = simulation_->entity(static_cast<sim::EntityId>(fx.entity))) {
                base = e->position();
            } else {
                return;
            }
            at = std::array<float, 3>{base[0] + fx.offset[0], base[1] + fx.offset[1], base[2] + fx.offset[2]};
        }
        particles_->place(fx.index, *at, placement);
    }
    // The frame effects drawn in the view are carried by: the view model's
    // space (its fov 54 across at 4:3) drawn in this view, as the view
    // model is, and moved 4 times as far out (past the near plane, 2) at
    // the same size on screen.
    void set_view_frame(const viewer::Camera& camera, const glm::mat4& projection) {
        const glm::mat4 v = camera.view();
        const glm::vec3 right(v[0][0], v[1][0], v[2][0]), up(v[0][1], v[1][1], v[2][1]), back(v[0][2], v[1][2], v[2][2]);
        const glm::vec3 eye = camera.view_position();
        view_aspect_ = std::abs(projection[1][1] / projection[0][0]);
        constexpr float kOut = 4.0f;
        const float lateral = std::tan(glm::radians(camera.fov) * 0.5f) * (4.0f / 3.0f) / std::tan(glm::radians(27.0f));
        const auto vec = [](const glm::vec3& x) { return particles::Vec3{x.x, x.y, x.z}; };
        view_frame_ = render::ParticleRenderer::ViewFrame{vec(eye), vec(-back * kOut), vec(-right * kOut * lateral),
                                                          vec(up * kOut * lateral), kOut * lateral};
    }
    // The env_particles the map's scripts turn on (docs/PARTICLES.md#scripted-effects;
    // client.dll's C_EnvParticle, 0x100af2cb): on, with a start it has not
    // made yet and no effect of it running, it starts one, so a TurnOn
    // while its last runs takes effect once that has ended (the tutorial's
    // muzzle flash, turned on every 0.2 s: a burst each time the last is
    // over). Turned off, its effect stops emitting and its particles finish.
    // Where: on whom it follows by its attach type (Tree over the body, Bone
    // at a bone's hitbox, HitBox along it, Origin the entity's place; a
    // held model's bone when the one it follows is a character's ornament or
    // gun; Attachment and ModelAttachmentNoFollow at a model attachment of
    // whatever it follows, an item or a prop too), else at its own place.
    // Those on from the map's start are the map's particle renderer's,
    // unless they follow a parent (sim::EnvParticle::from_start).
    void update_scripted_particles(float time) {
        if (!particles_ || !simulation_) {
            return;
        }
        // Jets and emitters in the order of their ids, as the table holds them.
        const std::vector<sim::EntityId>& jets = simulation_->ids_of<sim::EnvSteam>();
        const std::vector<sim::EntityId>& emitters = simulation_->ids_of<sim::EnvParticle>();
        for (std::size_t j = 0, k = 0; j < jets.size() || k < emitters.size();) {
            if (k == emitters.size() || (j < jets.size() && jets[j] < emitters[k])) {
                update_steam_jet(*static_cast<const sim::EnvSteam*>(simulation_->entity(jets[j++])), time);
                continue;
            }
            const sim::EntityId id = emitters[k++];
            const auto* e = static_cast<const sim::EnvParticle*>(simulation_->entity(id));
            if (e->from_start()) {
                // The map's own: only its rate (SetRateScale and its ramp:
                // Santa Monica's rain, ramped in and out by its timers).
                if (const auto fx = particles_->map_effect(static_cast<std::size_t>(id))) {
                    // Enhanced rain stands in for the rain that follows the player.
                    const bool replaced = rain_replaced(*e);
                    particles_->set_rate_scale(*fx, replaced ? 0.0f : e->rate_scale_at(simulation_->time()));
                    particles_->set_hidden(*fx, replaced);
                }
                continue;
            }
            const bool removed = e->removed();
            auto found = scripted_particles_.find(id);
            if (found == scripted_particles_.end()) {
                if (removed || e->starts() == 0) {
                    continue;
                }
                found = scripted_particles_.emplace(id, ScriptedParticle{}).first;
            }
            ScriptedParticle& sp = found->second;
            if (sp.fx && (particles_->ended(sp.fx->index) || (sp.stopping && time > sp.fx->until))) {
                particles_->remove(sp.fx->index);
                sp.fx.reset();
                sp.stopping = false;
            }
            if (sp.fx && !sp.stopping && (removed || !e->on())) {
                particles_->stop(sp.fx->index);
                sp.stopping = true;
                sp.fx->until = time + 10.0f;
            }
            if (!sp.fx && !removed && e->on() && e->starts() != sp.seen) {
                sp.seen = e->starts();
                sp.fx = start_scripted_particle(*e, time);
                sp.hidden = false; // (A new effect is drawn.)
            }
            if (sp.fx) {
                // SetRateScale as it changes (a ghoul croucher's fire, by
                // the player's distance), and ScriptHide.
                sp.fx->rate = rain_replaced(*e) ? 0.0f : e->rate_scale_at(simulation_->time());
                // A screen effect only in first person, unless hud_draw_third
                // (CViewRender::DrawViewModel, 0x10198fa0). Rain that
                // enhanced rain stands in for: not at all.
                const bool hide = e->hidden() || rain_replaced(*e) || (sp.fx->screen != CharacterEffect::Screen::No &&
                                                  third_person_.body_visible() && !e->hud_draw_third());
                if (sp.hidden != hide) {
                    sp.hidden = hide;
                    particles_->set_hidden(sp.fx->index, sp.hidden);
                }
                place_effect(*sp.fx);
            } else if (removed) {
                scripted_particles_.erase(found);
            }
        }
    }
    // The light_dynamics (docs/RENDERING.md#moving-lights), as client.dll's
    // C_DynamicLight::ClientThink (0x100ae070) makes its dlights each think:
    // unless it lights no models (flags 2), one at its place of its radius,
    // on the models only when it is a spot (an outer cone: then within its
    // cones along its forward); and a spot that lights the world (not flags
    // 1) another where its forward, traced as far as its radius against the
    // world (MASK_NPCWORLDSTATIC, 0x100ae336), meets something: of its
    // spotlight_radius, on the world only, its colour times (1 - how far
    // along) squared (0x100ae3cf). *OpenBL's:* the colour's exponent held
    // to 20 (the maps' brightness 75 and 100 would be 2^75 and 2^100: white
    // all the same, and finite).
    void update_moving_lights(float time) {
        if (!simulation_) {
            return;
        }
        const std::vector<sim::EntityId>& lights = simulation_->ids_of<sim::LightDynamic>();
        for (std::size_t i = 0; i < lights.size(); ++i) {
            const auto* l = static_cast<const sim::LightDynamic*>(simulation_->entity(lights[i]));
            if (l->removed() || l->hidden() || !l->on()) {
                continue; // Its lights die as their time runs out.
            }
            const int flags = l->flags();
            const float scale = std::ldexp(1.0f / 255.0f, std::min(l->exponent(), 20));
            const std::array<float, 3> colour{l->colour()[0] * scale, l->colour()[1] * scale, l->colour()[2] * scale};
            const auto [at, forward] = l->beam(*simulation_, true);
            const bool spot = l->outer_cone() > 0.0f;
            const int key = render::kLightDynamicKey + static_cast<int>(l->id()) * 2;
            constexpr float kLasts = 0.1f; // Remade every frame while it is on.
            if ((flags & 2) == 0) {
                render::DynamicLight d;
                d.origin = {at[0], at[1], at[2]};
                d.color = colour;
                d.radius = l->radius();
                d.world = (flags & 1) == 0 && !spot;
                d.direction = {forward[0], forward[1], forward[2]};
                if (spot) {
                    constexpr float kHalf = 3.14159265f / 360.0f;
                    d.cos_inner = std::cos(l->inner_cone() * kHalf);
                    d.cos_outer = std::cos(l->outer_cone() * kHalf);
                }
                dynamic_lights_.add(d, kLasts, time, key);
            }
            if (spot && (flags & 1) == 0) {
                const formats::Vec3 end{at[0] + forward[0] * l->radius(), at[1] + forward[1] * l->radius(),
                                        at[2] + forward[2] * l->radius()};
                const sim::Trace t = simulation_->trace(at, end, {0, 0, 0}, {0, 0, 0},
                                                        sim::contents::Solid | sim::contents::Window |
                                                            sim::contents::Grate | sim::contents::MonsterClip |
                                                            sim::contents::SkipProps);
                if (t.fraction < 1.0f) {
                    const float f = (1.0f - t.fraction) * (1.0f - t.fraction);
                    render::DynamicLight d;
                    d.origin = {t.end[0], t.end[1], t.end[2]};
                    d.color = {colour[0] * f, colour[1] * f, colour[2] * f};
                    d.radius = l->spot_radius();
                    d.model = false;
                    dynamic_lights_.add(d, kLasts, time, key + 1);
                }
            }
        }
    }
    // The glints on things worth a look (docs/scripting/inspection.md):
    // each one sim::inspection_glints has on runs its emitter
    // (Inspection_Emitter, a brush's Inspection_Brush_Emitter, a Malkavian's
    // Insight ones: client.dll's C_EnvParticle, turned on as it comes in
    // reach), its stars starting in its box (EntityBox, BrushEmitter) at the
    // size its distance gives. One that goes off stops emitting; its stars
    // finish (ending_effects_).
    void update_inspection_glints(float time) {
        if (!particles_ || !simulation_) {
            return;
        }
        const std::vector<sim::InspectionGlint> on = sim::inspection_glints(*simulation_);
        const auto end = [&](std::map<sim::EntityId, InspectionGlintFx>::iterator it) {
            particles_->stop(it->second.index);
            ending_effects_.push_back(CharacterEffect{it->second.index, 0, {}, false, CharacterEffect::Screen::No,
                                                      {0, 0, 0}, time + 10.0f});
            ending_effects_.back().fixed = std::array<float, 3>{0, 0, 0};
            return inspection_glints_.erase(it);
        };
        std::set<sim::EntityId> seen;
        for (const sim::InspectionGlint& g : on) {
            seen.insert(g.source);
            const particles::Vec3 centre{(g.box[0][0] + g.box[1][0]) * 0.5f, (g.box[0][1] + g.box[1][1]) * 0.5f,
                                         (g.box[0][2] + g.box[1][2]) * 0.5f};
            auto it = inspection_glints_.find(g.source);
            if (it != inspection_glints_.end() && (it->second.insight != g.insight || it->second.brush != g.brush)) {
                end(it);
                it = inspection_glints_.end();
            }
            if (it == inspection_glints_.end()) {
                const char* definition = g.brush ? (g.insight ? "Inspection_Brush_Insight_Emitter" : "Inspection_Brush_Emitter")
                                                 : (g.insight ? "Inspection_Insight_Emitter" : "Inspection_Emitter");
                const auto index = particles_->add(definition, centre);
                if (!index) {
                    continue;
                }
                it = inspection_glints_.emplace(g.source, InspectionGlintFx{*index, g.insight, g.brush}).first;
            }
            particles::SystemPlacement placement;
            placement.volume = std::array<particles::Vec3, 2>{
                particles::Vec3{g.box[0][0], g.box[0][1], g.box[0][2]},
                particles::Vec3{g.box[1][0], g.box[1][1], g.box[1][2]}};
            placement.size_scale = g.size;
            particles_->place(it->second.index, centre, placement);
        }
        for (auto it = inspection_glints_.begin(); it != inspection_glints_.end();) {
            it = seen.contains(it->first) ? std::next(it) : end(it);
        }
    }
    // An env_steam's jet (docs/PARTICLES.md#steam-jets), as client.dll's
    // C_SteamJet draws it (Source's): puffs at Rate a second leave its place
    // along its forward at Speed, spread up to SpreadSpeed across, live
    // JetLength / Speed seconds, grow StartSize to EndSize and fade in and
    // out, in its rendercolor at renderamt. Made as a particle definition of
    // those keys; a change of key is a new jet, the old one's puffs
    // finishing. *OpenBL's:* drawn with the furball sprite at
    // SteamRelease_Constant's strength (the original's
    // particle/particle_steamjet material is not a particle sprite here).
    void update_steam_jet(const sim::EnvSteam& e, float time) {
        const auto key = [&](std::string_view k, float fallback) {
            const std::string_view v = e.value(k);
            return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
        };
        const float rate = std::max(key("Rate", 26.0f), 0.0f), speed = std::max(key("Speed", 120.0f), 1.0f);
        const float spread = key("SpreadSpeed", 15.0f), length = std::max(key("JetLength", 80.0f), 1.0f);
        const float start = key("StartSize", 10.0f), end = key("EndSize", 25.0f);
        int r = 255, g = 255, b = 255;
        std::sscanf(std::string(e.value("rendercolor")).c_str(), "%d %d %d", &r, &g, &b);
        const float amount = key("renderamt", 255.0f) / 255.0f;
        const float life = length / speed;
        char name[256];
        std::snprintf(name, sizeof name, "_env_steam_%g_%g_%g_%g_%g_%g_%d_%d_%d_%g", rate, speed, spread, length, start, end,
                      r, g, b, amount);
        const bool wanted = e.on() && !e.removed();
        auto it = steam_jets_.find(e.id());
        if (it != steam_jets_.end() && (!wanted || it->second.second != name)) {
            // Off, or changed: it stops, what it gave off finishing.
            particles_->stop(it->second.first);
            ending_effects_.push_back(CharacterEffect{it->second.first, 0, {}, false, CharacterEffect::Screen::No,
                                                      {0, 0, 0}, time + life + 0.5f});
            const formats::Vec3 at = e.position();
            ending_effects_.back().fixed = std::array<float, 3>{at[0], at[1], at[2]};
            steam_jets_.erase(it);
            it = steam_jets_.end();
        }
        if (!wanted || it != steam_jets_.end()) {
            return;
        }
        const float angle = std::atan2(std::abs(spread), speed) * 57.29578f;
        const std::string puff = std::string(name) + "_puff";
        char text[1024];
        std::snprintf(text, sizeof text,
                      "Particle { loop \"1\" frames \"30\" spawn { particle \"%s\" rate \"%g\" theta \"-%g~%g\" phi \"-%g~%g\" } }",
                      puff.c_str(), rate, angle, angle, angle, angle);
        particles_->define(name, text);
        std::snprintf(text, sizeof text,
                      "Particle { frames \"%g\" sprite \"furball\" size \"%g,%g\" rotation \"0~360\" radius_speed \"%g\" "
                      "red \"%d\" green \"%d\" blue \"%d\" color \"0,%g,0\" mask \"0\" }",
                      life * 30.0f, start, end, speed, r, g, b, 14.0f * amount);
        particles_->define(puff, text);
        formats::Vec3 angles{};
        std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
        const formats::Vec3 at = e.position();
        if (const auto index = particles_->add(name, {at[0], at[1], at[2]}, {angles[0], angles[1], angles[2]})) {
            steam_jets_[e.id()] = {*index, name};
            std::cout << "env_steam: " << e.value("targetname") << " on" << std::endl;
        }
    }
    // A torch lit in a character's hands (vampire.dll's CWeaponMelee_Torch;
    // docs/PARTICLES.md#torches). Deployed by a living holder (StartFire,
    // 0x103e7530, its owner's IsAlive), it makes a TorchWeaponEmitter
    // env_particle on the weapon's "particle" attachment, attach type
    // ModelAttachmentNoFollow (0x103e77f0), and plays
    // Weapons/Melee/Torch/Fire_Loop.wav from it (0x103e7680: full volume,
    // 75 dB; the file loops itself). Holstered or dropped (StopFire,
    // 0x103e7580), both go, its flames finishing. OpenBL takes the torch's
    // wield model in a character's hands for deployed; the player's flame
    // is drawn only while its body is (*OpenBL's*: the original's
    // ShouldDraw tests the weapon it follows, not the player).
    void update_torch_flames(float time) {
        if (!particles_ || !characters_ || !simulation_ || !simulation_->rules()) {
            return;
        }
        if (!torch_models_) {
            torch_models_.emplace();
            if (const auto def = simulation_->rules()->item_defs.find("item_w_torch");
                def != simulation_->rules()->item_defs.end()) {
                for (const std::string* m : {&def->second.wield_model_m, &def->second.wield_model_f}) {
                    if (!m->empty()) {
                        torch_models_->push_back(formats::normalize_game_path(*m));
                    }
                }
            }
        }
        const sim::Player* player = simulation_->player();
        std::set<std::int32_t> lit;
        for (const std::int32_t holder : characters_->holders_of(*torch_models_)) {
            sim::EntityId source = sim::kNoEntity;
            if (holder == render::CharacterRenderer::kPlayerBody) {
                const sim::Character* c = player ? player->character() : nullptr;
                if (!walking_ || !c || sim::dead(*c)) {
                    continue;
                }
                source = player->id();
            } else if (holder >= 0) {
                const auto id = static_cast<sim::EntityId>(holder);
                const sim::Entity* e = simulation_->entity(id);
                const sim::Character* c = e ? simulation_->character(id) : nullptr;
                if (!e || e->removed() || e->hidden() || !c || sim::dead(*c)) {
                    continue;
                }
                source = id;
            } else {
                continue;
            }
            lit.insert(holder);
            auto it = torch_flames_.find(holder);
            if (it == torch_flames_.end()) {
                auto fx = start_effect("TorchWeaponEmitter", holder, "particle", false, {}, -1.0f,
                                       CharacterEffect::Screen::No, CharacterEffect::Fit::HeldAttachment);
                if (!fx) {
                    continue;
                }
                fx->children_follow = false;
                TorchFlame flame{std::move(*fx)};
                sim::Sound s;
                s.path = "Weapons/Melee/Torch/Fire_Loop.wav";
                s.source = source;
                s.volume = 1.0f;
                s.soundlevel = 75;
                flame.sound = simulation_->start_sound(std::move(s));
                it = torch_flames_.emplace(holder, std::move(flame)).first;
                std::cout << "torch: lit in "
                          << (holder == render::CharacterRenderer::kPlayerBody ? std::string("the player's")
                                                                               : "entity " + std::to_string(holder) + "'s")
                          << " hands at " << time << "\n";
            }
            place_effect(it->second.fx);
            if (const auto at = characters_->attachment_position(holder, "particle", true)) {
                it->second.last = *at;
            }
            if (holder == render::CharacterRenderer::kPlayerBody) {
                particles_->set_hidden(it->second.fx.index, !third_person_.body_visible());
            }
        }
        for (auto it = torch_flames_.begin(); it != torch_flames_.end();) {
            if (lit.contains(it->first)) {
                ++it;
                continue;
            }
            // Out: no longer emitting, where it was, what it gave off finishing.
            particles_->stop(it->second.fx.index);
            it->second.fx.until = time + 10.0f;
            it->second.fx.fixed = it->second.last;
            ending_effects_.push_back(std::move(it->second.fx));
            simulation_->stop_sound(it->second.sound);
            std::cout << "torch: out at " << time << "\n";
            it = torch_flames_.erase(it);
        }
    }
    std::optional<CharacterEffect> start_scripted_particle(const sim::EnvParticle& e, float time) {
        std::string definition(e.value("particle_definition"));
        // env_particle_hud's are named as files ("particles/Ethereal_HUD_
        // boom-emitter.txt"): the effect is the file's.
        if (definition.size() > 10 && sim::iequals(std::string_view(definition).substr(0, 10), "particles/")) {
            definition.erase(0, 10);
        }
        if (definition.size() > 4 && sim::iequals(std::string_view(definition).substr(definition.size() - 4), ".txt")) {
            definition.resize(definition.size() - 4);
        }
        std::string bone(e.value("bone"));
        const int type = e.attach_type();
        // On the player's screen (env_particle_hud, on its view model): the
        // view model's space, as the disciplines' view effects.
        if (const sim::Player* p = simulation_->player(); p && e.attached() == p->id() && e.on_screen()) {
            const auto screen = type == 5   ? CharacterEffect::Screen::Border
                                : type == 7 ? CharacterEffect::Screen::BottomAndSides
                                            : CharacterEffect::Screen::Center;
            auto fx = start_effect(definition, render::CharacterRenderer::kPlayerBody, {}, false, {}, -1.0f, screen);
            if (fx) {
                fx->rate = e.rate_scale_at(simulation_->time());
            }
            std::cout << "particle: " << e.targetname() << " (" << definition << ") on the screen"
                      << (fx ? "" : ": missing") << " at " << time << "\n";
            return fx;
        }
        // Attachment (6) and ModelAttachmentNoFollow (17): a model
        // attachment of what it follows, a character or not.
        const bool attachment = type == 6 || type == 17;
        const sim::Player* player = simulation_->player();
        std::int32_t on = -1;
        bool held = false;
        if (const sim::EntityId a = e.attached(); a != sim::kNoEntity) {
            if (player && a == player->id()) {
                on = render::CharacterRenderer::kPlayerBody;
            } else if (const sim::Entity* t = simulation_->entity(a)) {
                if (t->classname().starts_with("npc_") || attachment) {
                    on = static_cast<std::int32_t>(a);
                } else {
                    // An ornament: the character wearing it, or its parent.
                    const sim::EntityId owner = t->worn_by() != sim::kNoEntity ? t->worn_by() : t->parent();
                    if (const sim::Entity* o = simulation_->entity(owner); o && o->classname().starts_with("npc_")) {
                        on = static_cast<std::int32_t>(owner);
                        held = true;
                    }
                }
            }
        }
        std::optional<CharacterEffect> fx;
        if (on != -1) {
            const bool tree = type == 1 || type == 3;
            const auto fit = attachment    ? CharacterEffect::Fit::Attachment
                             : held        ? CharacterEffect::Fit::Held
                             : tree        ? CharacterEffect::Fit::BoneOrigin
                             : type == 2   ? CharacterEffect::Fit::Bone
                             : type == 4   ? CharacterEffect::Fit::HitBox
                                           : CharacterEffect::Fit::Origin;
            if (fit == CharacterEffect::Fit::Origin) {
                bone.clear();
            }
            fx = start_effect(definition, on, tree ? std::string("Bip01") : bone, tree, {}, -1.0f,
                              CharacterEffect::Screen::No, fit);
            if (fx) {
                fx->children_follow = type != 17;
            }
        } else {
            formats::Vec3 angles{};
            std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
            const formats::Vec3 at = e.position();
            if (const auto index = particles_->add(definition, {at[0], at[1], at[2]}, {angles[0], angles[1], angles[2]})) {
                fx = CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No, {0, 0, 0}, -1.0f};
                fx->fixed = std::array<float, 3>{at[0], at[1], at[2]};
            }
        }
        if (fx) {
            fx->rate = e.rate_scale_at(simulation_->time());
            if (!fx->fixed) {
                place_effect(*fx);
            }
        }
        std::cout << "particle: " << e.targetname() << " (" << definition << ") on"
                  << (on == -1 ? std::string(" its place") : " " + std::to_string(on) + (held ? " (held)" : ""))
                  << (fx ? "" : ": missing") << " at " << time;
        if (const auto where = fx && characters_ && on != -1 ? characters_->held_bone_position(on, bone) : std::nullopt;
            held && where) {
            std::cout << ", " << (*where)[0] << " " << (*where)[1] << " " << (*where)[2];
        }
        std::cout << "\n";
        return fx;
    }
    void update_character_effects(float time) {
        if (!particles_) {
            return;
        }
        // The player's disciplines.
        std::set<std::string> wanted;
        const sim::Player* player = simulation_->player();
        // stats.txt's Particle actions (CVStatAction_t Apply and Remove,
        // vampire.dll 0x1022ee50, 0x1022f140): one starts as the level
        // enters the action's Value and ends as it leaves, so Potence's
        // per-level effects start anew at each level (its flash again). On
        // the player, and on an NPC a script gives a discipline
        // (SetScriptedDiscipline: the alley fight's Jack, Potence 5), whose
        // screen effects are nobody's to see.
        const auto stat_particles = [&](const sim::Character& who, std::int32_t body, const std::string& prefix,
                                        std::set<std::string>& with_particles) {
            for (const sim::DisciplineParticle& d : sim::discipline_particles(who)) {
                std::string type = d.particle.attach_type;
                std::transform(type.begin(), type.end(), type.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const bool tree = type == "tree" || type == "bonetree";
                const auto screen = type == "screencenter"   ? CharacterEffect::Screen::Center
                                    : type == "screenborder" ? CharacterEffect::Screen::Border
                                                             : CharacterEffect::Screen::No;
                const auto fit = type == "bone" || type == "bonesinglepoint" ? CharacterEffect::Fit::Bone
                                 : type == "hitbox" || type == "hitboxvolumes" || type == "bonehitbox" ||
                                         type == "bonehitboxvolumes"
                                     ? CharacterEffect::Fit::HitBox
                                 : type == "origin" || type == "followorigin" ? CharacterEffect::Fit::Origin
                                                                              : CharacterEffect::Fit::BoneOrigin;
                if ((!tree && screen == CharacterEffect::Screen::No && fit == CharacterEffect::Fit::BoneOrigin) ||
                    (screen != CharacterEffect::Screen::No && body != render::CharacterRenderer::kPlayerBody)) {
                    continue;
                }
                with_particles.insert(d.discipline);
                const std::string key = prefix + d.discipline + "|" + d.value + "|" + d.particle.definition + "|" +
                                        d.particle.bone + "|" + type;
                wanted.insert(key);
                if (!discipline_effects_.contains(key)) {
                    if (auto fx = start_effect(d.particle.definition, body, d.particle.bone, tree, {}, -1.0f, screen, fit)) {
                        discipline_effects_.emplace(key, std::move(*fx));
                    }
                }
            }
        };
        // The disciplines' own visuals (CBaseCombatCharacter::
        // UpdateDisciplineVisuals, vampire.dll 0x100521e0), for a
        // discipline in force with no stats.txt particle (so never
        // Potence's in vanilla): each a CDisciplineParticle whose rate,
        // colour and size grow from the given share at level 1 to the
        // whole at 5 (its Update, 0x100511e0).
        struct Visual {
            const char* discipline;
            const char* definition;
            const char* bone;
            enum Kind { Tree, Bone, Origin, Border } kind;
            float rate, colour, size;
        };
        static constexpr Visual kVisuals[] = {
            {"Animalism", "D_Animalisim_BodySmoke_Emitter", "", Visual::Tree, 1.0f, 0.2f, 1.0f},
            {"Animalism", "D_Animalisim_Ground_Emitter", "", Visual::Origin, 0.1f, 1.0f, 1.0f},
            {"Auspex", "D_AuspexCast_Emitter", "Bip01 Head", Visual::Bone, 1.0f, 0.4f, 1.0f},
            {"Auspex", "D_AuspexView_Emitter", "", Visual::Border, 1.0f, 0.3f, 0.5f},
            {"Potence", "D_Potence_Emitter", "Bip01 L Hand", Visual::Bone, 0.5f, 0.1f, 1.0f},
            {"Potence", "D_Potence_Emitter", "Bip01 R Hand", Visual::Bone, 0.5f, 0.1f, 1.0f},
            {"Potence", "D_PotenceView_Emitter", "1", Visual::Border, 0.5f, 0.1f, 1.0f}, // Made twice.
            {"Potence", "D_PotenceView_Emitter", "2", Visual::Border, 0.5f, 0.1f, 1.0f},
            {"Thaumaturgy", "D_ThaumaturgyCast_Emitter", "Bip01 R Hand", Visual::Bone, 0.5f, 0.1f, 1.0f},
            {"Shield_of_Faith", "N_ShieldOfFaith_Emitter", "Bip01 Spine1", Visual::Bone, 1.0f, 0.2f, 1.0f},
            {"Divine_Vision", "N_DivineSight_Emitter", "Bip01 Head", Visual::Bone, 0.5f, 0.2f, 1.0f},
            {"Divine_Vision", "N_DivineSightView_Emitter", "", Visual::Border, 1.0f, 0.3f, 0.5f},
            {"Holy_Light", "N_HolyLight_Emitter", "Bip01 R Hand", Visual::Bone, 0.5f, 0.2f, 1.0f},
            {"Mind_Shield", "N_MindShield_Emitter", "Bip01 Head", Visual::Bone, 0.5f, 0.2f, 1.0f},
        };
        const std::vector<sim::EntityId>& npcs = simulation_->ids_of<sim::Npc>();
        for (std::size_t i = 0; i < npcs.size(); ++i) {
            const sim::EntityId id = npcs[i];
            const sim::Entity* e = simulation_->entity(id);
            const sim::Character* c = simulation_->character(id); // Made here if not yet (only NPCs have them).
            if (!c || e->removed() || e->hidden() || (player && id == player->id()) || sim::dead(*c)) {
                continue;
            }
            std::set<std::string> with_particles;
            const std::string prefix = "npc" + std::to_string(id) + "|";
            stat_particles(*c, static_cast<std::int32_t>(id), prefix, with_particles);
            // The same visuals on NPCs (UpdateDisciplineVisuals runs from
            // the NPCs' think too, 0x103246d0: Bach's shield), the screen's
            // borders aside.
            for (const Visual& v : kVisuals) {
                const int level = c->current(std::string("Active_") + v.discipline);
                if (level <= 0 || v.kind == Visual::Border || with_particles.contains(v.discipline)) {
                    continue;
                }
                const std::string key = prefix + "visual|" + v.definition + "|" + v.bone;
                wanted.insert(key);
                auto it = discipline_effects_.find(key);
                if (it == discipline_effects_.end()) {
                    auto fx = start_effect(v.definition, static_cast<std::int32_t>(id), v.bone, v.kind == Visual::Tree, {},
                                           -1.0f, CharacterEffect::Screen::No,
                                           v.kind == Visual::Bone     ? CharacterEffect::Fit::Bone
                                           : v.kind == Visual::Origin ? CharacterEffect::Fit::Origin
                                                                      : CharacterEffect::Fit::BoneOrigin);
                    if (!fx) {
                        continue;
                    }
                    it = discipline_effects_.emplace(key, std::move(*fx)).first;
                }
                const float t = static_cast<float>(std::min(level, 5) - 1) * 0.25f;
                it->second.rate = (v.rate + (1.0f - v.rate) * t) * particle_scale_;
                it->second.colour = v.colour + (1.0f - v.colour) * t;
                it->second.size = v.size + (1.0f - v.size) * t;
            }
        }
        if (walking_ && player && player->character()) {
            std::set<std::string> with_particles; // Disciplines with one: no hard-coded visuals.
            stat_particles(*player->character(), render::CharacterRenderer::kPlayerBody, "", with_particles);
            for (const Visual& v : kVisuals) {
                const int level = player->character()->current(std::string("Active_") + v.discipline);
                if (level <= 0 || with_particles.contains(v.discipline)) {
                    continue;
                }
                const std::string key = std::string("visual|") + v.definition + "|" + v.bone;
                wanted.insert(key);
                auto it = discipline_effects_.find(key);
                if (it == discipline_effects_.end()) {
                    const bool border = v.kind == Visual::Border;
                    auto fx = start_effect(v.definition, render::CharacterRenderer::kPlayerBody, border ? "" : v.bone,
                                           v.kind == Visual::Tree, {}, -1.0f,
                                           border ? CharacterEffect::Screen::Border : CharacterEffect::Screen::No,
                                           v.kind == Visual::Bone     ? CharacterEffect::Fit::Bone
                                           : v.kind == Visual::Origin ? CharacterEffect::Fit::Origin
                                                                      : CharacterEffect::Fit::BoneOrigin);
                    if (!fx) {
                        continue;
                    }
                    it = discipline_effects_.emplace(key, std::move(*fx)).first;
                }
                const float t = static_cast<float>(std::min(level, 5) - 1) * 0.25f;
                it->second.rate = (v.rate + (1.0f - v.rate) * t) * particle_scale_;
                it->second.colour = v.colour + (1.0f - v.colour) * t;
                it->second.size = v.size + (1.0f - v.size) * t;
            }
            // Obfuscate going on and off (vampire.dll 0x10147960, from
            // UpdateDisciplineVisuals at 0x100523dc, whatever stats.txt's
            // particles): from no level to one, D_ObfuscateIn_Emitter over
            // the body's bone tree (attach type 1, discipline 8: it lasts
            // while Obfuscate does, then stops and what it gave off lives
            // out its 10 s); back to none, D_ObfuscateOut_Emitter the same
            // way, which stops at once and lives out its 10 s. Both at the
            // shares 1, 0.3, 0.5 (the In's raised with the level as the
            // others'; the Out's at level 1's). The cover breaking is no
            // change of level: docs/scripting/disciplines.md#obfuscate.
            {
                const int level = player->character()->current("Active_Obfuscate");
                const auto fill = [&](CharacterEffect& fx, int at) {
                    const float t = static_cast<float>(std::clamp(at, 1, 5) - 1) * 0.25f;
                    fx.rate = particle_scale_; // (A rate share of 1: whole at every level.)
                    fx.colour = 0.3f + (1.0f - 0.3f) * t;
                    fx.size = 0.5f + (1.0f - 0.5f) * t;
                };
                if (level > 0) {
                    const std::string key = "visual|D_ObfuscateIn_Emitter|";
                    wanted.insert(key);
                    auto it = discipline_effects_.find(key);
                    if (it == discipline_effects_.end()) {
                        if (auto fx = start_effect("D_ObfuscateIn_Emitter", render::CharacterRenderer::kPlayerBody, "",
                                                   true, {}, -1.0f)) {
                            it = discipline_effects_.emplace(key, std::move(*fx)).first;
                        }
                    }
                    if (it != discipline_effects_.end()) {
                        fill(it->second, level);
                    }
                } else if (obfuscate_was_on_) {
                    if (auto fx = start_effect("D_ObfuscateOut_Emitter", render::CharacterRenderer::kPlayerBody, "",
                                               true, {}, time + 10.0f)) {
                        fill(*fx, 1);
                        place_effect(*fx);
                        timed_effects_.push_back(std::move(*fx));
                    }
                }
                obfuscate_was_on_ = level > 0;
            }
            // The highlight (TgtHightlightParticle) on whom a power aimed at
            // others is aimed at, kept while the view stays on them: at their
            // head, as one point (client.dll 0x100a62f6: the target's "Bip01
            // Head", attach type 2, Bone; it was spread along the whole body).
            if (aim_power_ && aim_target_ != sim::kNoEntity && !aim_power_->highlight_particle.empty()) {
                const std::string key =
                    "aim|" + aim_power_->highlight_particle + "|" + std::to_string(aim_target_);
                wanted.insert(key);
                if (!discipline_effects_.contains(key)) {
                    if (auto fx = start_effect(aim_power_->highlight_particle, static_cast<std::int32_t>(aim_target_),
                                               "Bip01 Head", false, {}, -1.0f, CharacterEffect::Screen::No,
                                               CharacterEffect::Fit::Bone)) {
                        discipline_effects_.emplace(key, std::move(*fx));
                    }
                }
            }
        }
        // A power's particles kept as long as what they belong to: `block`'s
        // on `on`, one each by `prefix` (the one-shot env_particles are
        // played as a hit begins: play_discipline_fx).
        const auto lasting = [&](const std::string& prefix, const formats::DisciplineBlock& block, sim::EntityId on) {
            const bool mine = player && on == player->id();
            const std::int32_t body = mine ? render::CharacterRenderer::kPlayerBody : static_cast<std::int32_t>(on);
            for (const formats::DisciplineTargetParticle& part : block.particles) {
                if ((part.first_person && !mine) || formats::iequals(part.entity, "env_particle")) {
                    continue;
                }
                std::string type = part.attach_type;
                std::transform(type.begin(), type.end(), type.begin(),
                               [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                const bool tree = type.starts_with("bonetree");
                const auto screen = type == "screencenter"   ? CharacterEffect::Screen::Center
                                    : type == "screenborder" ? CharacterEffect::Screen::Border
                                                             : CharacterEffect::Screen::No;
                const std::string key = prefix + "|" + part.name + "|" + part.attach_name + "|" + type;
                wanted.insert(key);
                if (!discipline_effects_.contains(key)) {
                    if (auto fx = start_effect(part.name, body, tree ? std::string("Bip01") : part.attach_name, tree, {},
                                               -1.0f, screen,
                                               tree || screen != CharacterEffect::Screen::No
                                                   ? CharacterEffect::Fit::BoneOrigin
                                                   : CharacterEffect::Fit::Bone)) {
                        discipline_effects_.emplace(key, std::move(*fx));
                    }
                }
            }
        };
        // Blood Boil (docs/scripting/disciplines.md#blood-boil): its victims
        // throb while Fx_Bloodthrob is on them (render fx 29, its start
        // marked: 0x101f8b8e), and one bursts with the inner blast's
        // Effect_Src_Hit, the nova, left where it was (Detach) at its spine.
        if (walking_ && characters_) {
            std::set<sim::EntityId> throbbing;
            for (const sim::DisciplineHit& h : simulation_->discipline_hits().hits()) {
                if (const sim::Character* c = simulation_->character(h.target); c && c->fx("Fx_Bloodthrob") > 0) {
                    throbbing.insert(h.target);
                }
            }
            for (const sim::EntityId id : throbbing) {
                if (!throb_started_.contains(id)) {
                    throb_started_[id] = time;
                    characters_->set_throb(static_cast<std::int32_t>(id), time);
                }
            }
            for (auto it = throb_started_.begin(); it != throb_started_.end();) {
                if (!throbbing.contains(it->first)) {
                    characters_->set_throb(static_cast<std::int32_t>(it->first), std::nullopt);
                    it = throb_started_.erase(it);
                } else {
                    ++it;
                }
            }
        }
        for (const sim::DisciplineHits::Burst& b : simulation_->discipline_hits().take_bursts()) {
            std::cout << "discipline: " << b.victim << " bursts\n";
            const formats::DisciplineTarget* inner = nullptr;
            for (const formats::DisciplineTarget& p : simulation_->rules()->discipline_targets) {
                if (formats::iequals(p.internal_name, b.power)) {
                    inner = &p;
                    break;
                }
            }
            if (!inner || !particles_) {
                continue;
            }
            // And the victim template's DeathGibParticle
            // (D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter for all: the
            // templates' default, 0x101d42a0): its 400 drops leave the stains
            // the original's footage shows on the walls and the floor
            // (inferred: what plays it was not found).
            {
                const std::array<float, 3> at{b.at[0], b.at[1], b.at[2] + 40.0f};
                if (const auto index = particles_->add(b.gib_particle.empty() ? std::string("D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter")
                                                                             : b.gib_particle,
                                                       at)) {
                    timed_effects_.push_back(CharacterEffect{*index, static_cast<std::int32_t>(b.victim), {}, false,
                                                             CharacterEffect::Screen::No, {0, 0, 0}, time + 10.0f});
                    timed_effects_.back().fixed = at;
                }
            }
            for (const formats::DisciplineTargetParticle& part : inner->source_hit.particles) {
                std::array<float, 3> at{b.at[0], b.at[1], b.at[2] + 40.0f};
                if (characters_ && !part.attach_name.empty()) {
                    if (const auto bone = characters_->bone_position(static_cast<std::int32_t>(b.victim), part.attach_name)) {
                        at = *bone;
                    }
                }
                if (const auto index = particles_->add(part.name, at)) {
                    timed_effects_.push_back(CharacterEffect{*index, static_cast<std::int32_t>(b.victim), {}, false,
                                                             CharacterEffect::Screen::No, {0, 0, 0}, time + 10.0f});
                    timed_effects_.back().fixed = at;
                }
            }
        }
        // The war form's change (docs/scripting/disciplines.md#the-war-form):
        // as each starts, the burst at the spine (vampire.dll 0x101f8a8d:
        // D_ProteanTransform_Emitter at "Bip01 Spine2").
        if (walking_ && player && player->wolf_morph_start() >= 0 && player->wolf_morph_start() != wolf_morph_seen_) {
            wolf_morph_seen_ = player->wolf_morph_start();
            if (auto fx = start_effect("D_ProteanTransform_Emitter", render::CharacterRenderer::kPlayerBody,
                                       "Bip01 Spine2", false, {}, time + 10.0f)) {
                timed_effects_.push_back(std::move(*fx));
            }
            std::cout << "war form: changing " << (player->wolf_morph_to_beast() ? "into the beast" : "back") << "\n";
        }
        // Presence about the player (docs/scripting/disciplines.md#presence):
        // Fx_Presence going on starts the power of the rating's level on
        // its bearer (vampire.dll 0x101f8ac0: its Effect_Src_Instant, the
        // waves along the body, the nova at the spine, the rings in the
        // view), and its coming off ends it (0x101e40b0).
        if (walking_ && player && player->character() && player->character()->fx("Fx_Presence") > 0) {
            const int rating = std::clamp(player->character()->current("Presence"), 1, 5);
            for (const formats::DisciplineTarget& p : simulation_->rules()->discipline_targets) {
                if (formats::iequals(p.discipline, "Presence") && p.level == rating) {
                    lasting("presence", p.source_instant, player->id());
                    break;
                }
            }
        }
        // A hit with no time of its own (Duration -1: Presence's daze and
        // mesmerizing, Blood Shield's): its Effect_Tgt_Hit while it lasts.
        for (const sim::DisciplineHit& h : simulation_->discipline_hits().hits()) {
            if (h.until >= 0) {
                continue;
            }
            if (const formats::DisciplineBlock* table = hit_table(h)) {
                if (const formats::DisciplineBlock* fx = table->block("Effect_Tgt_Hit")) {
                    lasting("hit|" + std::to_string(h.target) + "|" + h.power + "|" + h.table, *fx, h.target);
                }
            }
        }
        // The player's own are drawn only in the view they belong to
        // (C_EnvParticle::ShouldDraw, client.dll 0x100aef40: one on the
        // body while the camera is third person or turning to it; and
        // CViewRender::DrawViewModel, 0x10198fa0: one on the screen while it
        // is not, m_bHUDDrawThird being 0), running all the while.
        const bool third = third_person_.body_visible();
        const auto show = [&](const CharacterEffect& fx) {
            if (fx.entity == render::CharacterRenderer::kPlayerBody) {
                particles_->set_hidden(fx.index, (fx.screen != CharacterEffect::Screen::No) == third);
            }
        };
        for (auto it = discipline_effects_.begin(); it != discipline_effects_.end();) {
            if (!wanted.contains(it->first)) {
                particles_->stop(it->second.index);
                it->second.until = time + 10.0f;
                ending_effects_.push_back(std::move(it->second));
                it = discipline_effects_.erase(it);
                continue;
            }
            place_effect(it->second);
            show(it->second);
            ++it;
        }
        for (auto it = ending_effects_.begin(); it != ending_effects_.end();) {
            if (time > it->until) {
                particles_->remove(it->index);
                it = ending_effects_.erase(it);
                continue;
            }
            place_effect(*it);
            show(*it);
            ++it;
        }
        // Auspex (docs/scripting/disciplines.md#auspex): an aura on everyone
        // alive within its radius, by their mood and kind, along their bodies;
        // Protean's heat instead when Protean is the higher.
        std::set<sim::EntityId> aura_seen;
        if (walking_ && player && player->character()) {
            const sim::AuraSight sight = sim::aura_sight(*player->character());
            const formats::Vec3 eye = player->eye();
            for (sim::EntityId id = 0; sight.kind != sim::AuraSight::Kind::None && id < simulation_->entity_count(); ++id) {
                const sim::Entity* e = simulation_->entity(id);
                const sim::Character* c = simulation_->character(id);
                if (!e || !c || e->hidden() || e->removed() || sim::dead(*c) || !sim::npc_character_class(e->classname())) {
                    continue;
                }
                const formats::Vec3 at = e->position();
                if (std::hypot(at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]) > sight.radius) {
                    continue;
                }
                // The mood (sim::aura_mood): by the NPC's state, as OpenBL
                // keeps it in pieces: its fight, its fright, suspicion or
                // alert, its obliviousness. OpenBL's NPCs never frenzy, and
                // no shipped hit makes one D_MILDLY_CRAZY. Divine Vision:
                // Kindred angry, the rest innocent (0x10053834).
                std::string definition = "D_Protean_HeatEmitter";
                if (sight.kind == sim::AuraSight::Kind::Aura) {
                    std::string mood;
                    if (sight.divine) {
                        mood = c->kindred ? "Angry" : "Innocent";
                    } else {
                        using S = game::NpcReactions::State;
                        sim::NpcState state = sim::NpcState::Idle;
                        const auto* npc = dynamic_cast<const sim::Npc*>(e);
                        if (npc_combat_.fighting(id)) {
                            state = sim::NpcState::Combat;
                        } else if (const S s = npc_reactions_.state(id); s == S::Fleeing) {
                            state = sim::NpcState::Fleeing;
                        } else if (s == S::Cowering) {
                            state = sim::NpcState::Cowering;
                        } else if (s == S::Suspicion) {
                            state = sim::NpcState::CriminalSuspicion;
                        } else if (s != S::None) {
                            state = sim::NpcState::Alert;
                        } else if (npc && npc->oblivious()) {
                            state = sim::NpcState::Oblivious;
                        }
                        mood = sim::aura_mood(state, npc_combat_.hates_player(*simulation_, id));
                    }
                    if (mood.empty()) {
                        continue;
                    }
                    definition = sim::aura_effect(mood, c->kindred);
                }
                aura_seen.insert(id);
                auto it = aura_effects_.find(id);
                if (it != aura_effects_.end() && it->second.first != definition) {
                    particles_->remove(it->second.second.index);
                    aura_effects_.erase(it);
                    it = aura_effects_.end();
                }
                if (it == aura_effects_.end()) {
                    if (auto fx = start_effect(definition, static_cast<std::int32_t>(id), "Bip01", true, {}, -1.0f)) {
                        it = aura_effects_.emplace(id, std::make_pair(definition, std::move(*fx))).first;
                    } else {
                        continue;
                    }
                }
                place_effect(it->second.second);
            }
        }
        for (auto it = aura_effects_.begin(); it != aura_effects_.end();) {
            if (!aura_seen.contains(it->first)) {
                particles_->remove(it->second.second.index);
                it = aura_effects_.erase(it);
            } else {
                ++it;
            }
        }
        // Damage as it lands (vampire.dll's CBaseCombatCharacter::
        // CreateDamageEffects, 0x10330d00; docs/scripting/damage.md#damage-effects):
        // burning (DMG_BURN) sets the body alight for 4 to 5.5 seconds, the
        // player's screen burning at its foot and sides as long; freezing
        // (DMG_FREEZE) and shocks (DMG_SHOCK) their body effects, and for the
        // player theirs on the screen; each with its sound.
        // Points float up over an NPC (never the player; the invincible
        // take no damage to float, sim::World::hurt_npc): docs/UI.md#damage-floaters.
        for (const sim::World::Floater& f : simulation_->take_floaters()) {
            if (const sim::Entity* hit =
                    player && f.victim == player->id() ? nullptr : simulation_->entity(f.victim);
                hit && sim::npc_character_class(hit->classname())) {
                floaters_.hit(f.victim, f.points, time);
            }
        }
        for (const sim::World::DamageEvent& d : simulation_->take_damage_events()) {
            const bool mine = player && d.victim == player->id();
            comfort_.interrupt(d.victim); // COND_LIGHT_DAMAGE, COND_HEAVY_DAMAGE.
            const std::int32_t body =
                mine ? render::CharacterRenderer::kPlayerBody : static_cast<std::int32_t>(d.victim);
            auto effect = [&](const char* definition, float seconds, CharacterEffect::Screen screen) {
                const bool tree = screen == CharacterEffect::Screen::No;
                if (auto fx = start_effect(definition, body, tree ? "Bip01" : "", tree, {}, time + seconds, screen)) {
                    timed_effects_.push_back(std::move(*fx));
                }
            };
            // An NPC that catches fire with its own schedule is lit by its
            // ignition (below), not by each burn: one alight already, or
            // within 15 s of its last fire, gets no new fire
            // (CreateDamageEffects skips it, 0x10330ee7).
            const sim::Entity* burnt = mine ? nullptr : simulation_->entity(d.victim);
            if ((d.bits & 8) && !(burnt && sim::catches_fire_class(burnt->classname()))) { // DMG_BURN.
                const float burn = std::uniform_real_distribution<float>(4.0f, 5.5f)(melee_rng_);
                effect("DMGFX_body_fire_emitter", burn, CharacterEffect::Screen::No);
                if (mine) {
                    effect("DMGFX_hud_fire_emitter", burn, CharacterEffect::Screen::BottomAndSides);
                }
                simulation_->play_sound(d.victim, "environmental/fire/fire_hit.wav");
            }
            if (d.bits & 16) { // DMG_FREEZE.
                effect("DMGFX_body_freeze_emitter", 3.0f, CharacterEffect::Screen::No);
                if (mine) {
                    effect("DMGFX_hud_freeze_emitter", 3.0f, CharacterEffect::Screen::Center);
                }
                simulation_->play_sound(d.victim, "interface/stealth_discovered.wav");
            }
            if (d.bits & 256) { // DMG_SHOCK.
                effect("DMGFX_body_shock_emitter", 3.0f, CharacterEffect::Screen::No);
                if (mine) {
                    effect("DMGFX_hud_shock_emitter", 3.0f, CharacterEffect::Screen::Center);
                }
                simulation_->play_sound(d.victim, "disciplines/potence/melee_hit.wav");
            }
            // A blast (DMG_BLAST, 64) throws the player: away from the
            // damage's attacker, centre to centre (backward with none), at
            // its damage x 50 units a second within 200 and 1000, the
            // vertical share tripled, added to its velocity (0x10331144;
            // CBasePlayer's 0x10171150 takes it, NPCs' is empty). OpenBL
            // plays the flying knockback for it.
            if ((d.bits & 64) && mine && !player->dead()) {
                const formats::Vec3 at = player->feet();
                const formats::Vec3 centre{at[0], at[1], at[2] + 36.0f};
                const sim::Entity* from = d.attacker != sim::kNoEntity ? simulation_->entity(d.attacker) : nullptr;
                formats::Vec3 source;
                if (from) {
                    source = from->origin();
                } else {
                    const float yaw = player->facing() * 0.017453292f;
                    source = {centre[0] + std::cos(yaw), centre[1] + std::sin(yaw), centre[2]};
                }
                const formats::Vec3 dir{centre[0] - source[0], centre[1] - source[1], centre[2] - source[2]};
                const float length = std::max(std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]), 1e-3f);
                const float speed = sim::blast_throw_speed(d.points);
                const formats::Vec3& v = player->velocity();
                const formats::Vec3 thrown{v[0] + dir[0] / length * speed, v[1] + dir[1] / length * speed,
                                           v[2] + dir[2] / length * speed * 3.0f};
                static constexpr const char* kAway[] = {"BACK", "LEFT", "FORWARD", "RIGHT"};
                const game::StruckSide side = game::struck_side(at, player->facing(), source);
                const std::string into = std::string("ACT_KNOCKBACK_FLYING_INTO_") + kAway[static_cast<int>(side)];
                sim::Player& me = *simulation_->player();
                if (!throw_player(me, thrown, source, into)) {
                    me.launch(thrown);
                }
                std::cout << "blast: thrown at " << speed << " (" << into << ")\n";
            }
        }
        // NPCs catching fire (docs/scripting/damage.md#catching-fire): the
        // fire on the body for its time with fire_hit.wav, and the schedule
        // (game::NpcFires); a fire put out at the burning loop's end stops,
        // and what it gave off is gone 2 s on (0x100fbbb0).
        for (const sim::World::Ignition& ig : simulation_->take_ignitions()) {
            const auto id = static_cast<std::int32_t>(ig.npc);
            if (auto fx = start_effect("DMGFX_body_fire_emitter", id, "Bip01", true, {}, time + ig.seconds,
                                       CharacterEffect::Screen::No)) {
                fire_effects_[ig.npc].emplace_back(fx->index, time + ig.seconds);
                timed_effects_.push_back(std::move(*fx));
            }
            simulation_->play_sound(ig.npc, "environmental/fire/fire_hit.wav");
            npc_fires_.ignite(*simulation_, npc_actions_, ig.npc, fight_clock_, fire_cannot_take(ig.npc));
        }
        for (auto it = fire_effects_.begin(); it != fire_effects_.end();) {
            std::erase_if(it->second, [&](const auto& f) { return time > f.second; });
            it = it->second.empty() ? fire_effects_.erase(it) : std::next(it);
        }
        for (const sim::EntityId out : simulation_->take_fires_out()) {
            const auto fires = fire_effects_.find(out);
            if (fires == fire_effects_.end()) {
                continue;
            }
            for (auto e = timed_effects_.begin(); e != timed_effects_.end();) {
                const bool fire = std::any_of(fires->second.begin(), fires->second.end(),
                                              [&](const auto& f) { return f.first == e->index; });
                if (!fire) {
                    ++e;
                    continue;
                }
                particles_->stop(e->index);
                e->until = time + 2.0f;
                ending_effects_.push_back(std::move(*e));
                e = timed_effects_.erase(e);
            }
            fire_effects_.erase(fires);
        }
        // Kindred burning to ash as they die (docs/scripting/damage.md#burning-death;
        // CBaseAnimating::BurnModel, vampire.dll 0x10090580): the body in
        // BurnPeel with its skeleton in it, and on each hitbox's bone
        // DMGFX_vampire_death along its hitboxes (attach type 4), its rate
        // ramped to nothing from 0.1 s over 1.5 s (SetRateScale 0,
        // SetRampTime 1.5 at 0x100fbc50), gone 1.6 s after that.
        // The player's body waits until it is drawn: killed in first person
        // it is made only as the death camera draws back, and the burn
        // starts from its death all the same.
        for (const sim::World::Burning& b : simulation_->take_burnings()) {
            burnings_waiting_.push_back({b, time});
        }
        for (auto it = burnings_waiting_.begin(); characters_ && it != burnings_waiting_.end();) {
            const sim::World::Burning& b = it->first;
            const float start = it->second;
            const std::int32_t body = player && b.body == player->id() ? render::CharacterRenderer::kPlayerBody
                                                                        : static_cast<std::int32_t>(b.body);
            if (body == render::CharacterRenderer::kPlayerBody && characters_->hitbox_bones(body).empty()) {
                ++it;
                continue;
            }
            it = burnings_waiting_.erase(it);
            // The corpse keeps the pose it died in (the original burns a
            // client ragdoll or a static copy of the body, SpawnStaticCorpse
            // 0x1032be80): held there unless a ragdoll takes it.
            // (Not a living one, the Pestilence's (World::burn_model): it
            // goes on moving as it burns.)
            if (!b.alive && !dying_.contains(b.body) && !ragdolls_.contains(b.body)) {
                if (auto pose = characters_->bone_pose(body)) {
                    characters_->set_ragdoll(body, std::move(*pose));
                }
            }
            characters_->set_burn(body, start, b.skeleton);
            for (const std::string& bone : characters_->hitbox_bones(body)) {
                if (auto fx = start_effect("DMGFX_vampire_death", body, bone, false, {}, start + 1.7f,
                                           CharacterEffect::Screen::No, CharacterEffect::Fit::HitBox)) {
                    fx->ramp = {start + 0.1f, start + 1.6f};
                    timed_effects_.push_back(std::move(*fx));
                }
            }
            std::cout << "burning death: " << b.body << " at " << start << " (drawn at " << time << ")\n";
        }
        // Powers aimed at others (docs/scripting/disciplines.md#powers-aimed-at-others):
        // a cast's effects on the caster; the hits begun take their victims
        // (their schedules, the particles and sounds on them), those ended
        // let them go with their end's.
        if (cast_fx_) {
            if (player) {
                play_discipline_fx(cast_fx_->source_instant, player->id(), -1.0, time);
                play_discipline_fx(cast_fx_->source_hit, player->id(), -1.0, time);
            }
            cast_fx_ = nullptr;
        }
        // Projectiles sent: their particle flies from where they left to
        // the target until they land, their model with it (draw_flight_models).
        for (const sim::DisciplineFlight& f : simulation_->discipline_hits().take_flights()) {
            const float end = time + static_cast<float>(std::max(0.0, f.arrives - simulation_->time()));
            if (!f.particle.empty()) {
                if (auto fx = start_effect(f.particle, render::CharacterRenderer::kPlayerBody, "", false, {}, end)) {
                    fx->fixed = {f.from[0], f.from[1], f.from[2]};
                    fx->flight = CharacterEffect::Flight{f.from, f.target, time, end, f.particle_dies_on_hit, f.serial};
                    timed_effects_.push_back(std::move(*fx));
                }
            }
            if (!f.sound.empty()) {
                simulation_->play_sound(f.caster, f.sound);
            }
            std::cout << "discipline: " << f.name << " flies\n";
        }
        // Gone without landing: the particle ends where the flight stopped
        // (at once when it dies on its hit, else what it gave off finishing,
        // the projectile's UTIL_Remove, 0x101ee7d0); an interrupted one
        // plays its Effect_Src_Proj_Interrupt on its caster (0x101dd090).
        for (const sim::DisciplineFlight& f : simulation_->discipline_hits().take_broken()) {
            for (CharacterEffect& fx : timed_effects_) {
                if (fx.flight && fx.flight->serial == f.serial) {
                    fx.fixed = {f.at[0], f.at[1], f.at[2]};
                    particles_->place(fx.index, *fx.fixed, particles::SystemPlacement{});
                    fx.flight->from = f.at;
                    fx.flight->target = sim::kNoEntity;
                    fx.until = std::min(fx.until, time);
                }
            }
            const char* why = f.broken == sim::DisciplineFlight::Broken::Blocked      ? "stopped by the world"
                              : f.broken == sim::DisciplineFlight::Broken::OutOfRange ? "out of range"
                                                                                      : "broken off";
            std::cout << "discipline: " << f.name << " " << why << "\n";
            if (f.broken != sim::DisciplineFlight::Broken::Interrupted) {
                continue;
            }
            for (const formats::DisciplineTarget& t : simulation_->rules()->discipline_targets) {
                if (formats::iequals(t.internal_name, f.power) && t.projectile) {
                    if (const formats::DisciplineBlock* fx = t.projectile->block("Effect_Src_Proj_Interrupt")) {
                        play_discipline_fx(*fx, f.caster, -1.0, time);
                    }
                    break;
                }
            }
        }
        for (const sim::DisciplineHit& h : simulation_->discipline_hits().take_begun()) {
            discipline_victims_.begin(*simulation_, npc_actions_, npc_combat_, npc_reactions_, h, fight_clock_);
            // Killed as it lands (Blood Strike's bolt): such a hit never
            // ends, so it falls now, knocked back from the caster as a
            // fist's killing blow knocks it (OpenBL's push; the original's
            // ragdoll force is not read).
            if (const sim::Character* c = simulation_->character(h.target);
                c && sim::dead(*c) && !dying_.contains(h.target) && !ragdolls_.contains(h.target)) {
                const sim::Entity* victim = simulation_->entity(h.target);
                const sim::Entity* caster = simulation_->entity(h.caster);
                if (victim && !victim->removed()) {
                    float dx = 0, dy = 0;
                    if (caster) {
                        dx = victim->position()[0] - caster->position()[0];
                        dy = victim->position()[1] - caster->position()[1];
                        const float d = std::max(std::hypot(dx, dy), 1.0f);
                        dx /= d;
                        dy /= d;
                    }
                    if (characters_ && victim->number("cantdropweapons") == 0) {
                        characters_->set_weapon(static_cast<std::int32_t>(h.target), {}); // Dropped.
                    }
                    dying_[h.target] = {dx * 120.0f, dy * 120.0f, 40.0f};
                }
            }
            // An NPC's cast on itself (SetBloodShieldDiscipline): its
            // Effect_Src_Instant and _Hit on it, as the player's own cast's.
            if (const sim::Player* me = simulation_->player(); h.caster == h.target && (!me || h.caster != me->id())) {
                for (const formats::DisciplineTarget& t : simulation_->rules()->discipline_targets) {
                    if (formats::iequals(t.internal_name, h.power)) {
                        play_discipline_fx(t.source_instant, h.caster, -1.0, time);
                        play_discipline_fx(t.source_hit, h.caster, -1.0, time);
                        break;
                    }
                }
            }
            if (const formats::DisciplineBlock* table = hit_table(h)) {
                if (const formats::DisciplineBlock* fx = table->block("Effect_Tgt_Hit")) {
                    // (One with no time of its own keeps its particles
                    // while it lasts, above: here its sounds and one-shots.)
                    play_discipline_fx(*fx, h.target, h.until, time, h.until < 0, &h);
                }
            }
            if (h.aura) {
                std::cout << "discipline: " << h.name << " on " << h.target << " (" << h.table << ")\n";
            }
        }
        for (const sim::DisciplineHit& h : simulation_->discipline_hits().take_ended()) {
            discipline_victims_.end(*simulation_, npc_actions_, npc_combat_, h, fight_clock_);
            // Its lasting particles (Mass Hallucination's swirl over the
            // head, 20 s) end with it, early too (the victim dead): no longer
            // emitting, what they gave off finishing (TurnOff, then SUB_Remove
            // in 10 s, as a discipline's own effects end).
            const std::int32_t body = player && h.target == player->id() ? render::CharacterRenderer::kPlayerBody
                                                                         : static_cast<std::int32_t>(h.target);
            for (auto it = timed_effects_.begin(); it != timed_effects_.end();) {
                if (it->entity == body && it->hit && it->hit->first == h.power && it->hit->second == h.until) {
                    particles_->stop(it->index);
                    it->until = time + 10.0f;
                    it->hit.reset();
                    ending_effects_.push_back(std::move(*it));
                    it = timed_effects_.erase(it);
                } else {
                    ++it;
                }
            }
            // Dead of it (a suicide, the vision of death): limp where it stands.
            if (const sim::Character* c = simulation_->character(h.target);
                c && sim::dead(*c) && !dying_.contains(h.target) && !ragdolls_.contains(h.target)) {
                dying_[h.target] = {0.0f, 0.0f, 0.0f};
            }
            if (const formats::DisciplineBlock* table = hit_table(h)) {
                const formats::DisciplineBlock* after = table->block(h.interrupted ? "OnInterrupt" : "OnEnd");
                if (const formats::DisciplineBlock* fx = after ? after->block("Effect_Tgt_Hit") : nullptr) {
                    play_discipline_fx(*fx, h.target, -1.0, time);
                }
            }
        }
        discipline_victims_.update(*simulation_, npc_actions_, npc_combat_, fight_clock_);
        for (const std::string& line : discipline_victims_.take_log()) {
            std::cout << "discipline: " << line << "\n";
        }
        // The Pestilence's victims, their weapons dropped (TASK_DROP_ALL_WEAPONS).
        for (const sim::EntityId id : discipline_victims_.take_disarmed()) {
            if (characters_) {
                characters_->set_weapon(static_cast<std::int32_t>(id), {});
            }
        }
        npc_fires_.update(*simulation_, npc_actions_, fight_clock_);
        for (const std::string& line : npc_fires_.take_log()) {
            std::cout << "fire: " << line << "\n";
        }
        // Obfuscate's cover (docs/scripting/perception.md#obfuscate): broken,
        // D_ObfuscateBroke_Emitter on the player's spine (vampire.dll
        // 0x10147710) and Obfuscate_Unhidden.wav; back, Obfuscate_Hidden.wav
        // (stats.txt's Snd_Extra2UI and Snd_Extra1UI).
        if (player) {
            // Infobar messages (locks, keys, ...): the console, and the HUD's
            // lines or its centred notice (docs/UI.md#messages).
            for (sim::World::InfobarMessage& m : simulation_->take_infobars()) {
                std::fwrite(m.text.data(), 1, m.text.size(), stdout);
                std::fputc('\n', stdout);
                infobars_.push_back(std::move(m));
            }
            sim::Perception& senses = simulation_->perception();
            // Obfuscate's cover: why it broke and its timer are infobar lines
            // (sim::Perception sends them); here its look, effect and sounds.
            {
                const sim::Character* sheet = player->character();
                obfuscate_look_.update(sheet ? sheet->current("Active_Obfuscate") : 0, senses.cover(),
                                       std::clamp(time - obfuscate_look_time_, 0.0f, 1.0f));
                obfuscate_look_time_ = time;
            }
            senses.take_lurking_change();
            if (senses.take_cover_broken()) {
                if (auto fx = start_effect("D_ObfuscateBroke_Emitter", render::CharacterRenderer::kPlayerBody,
                                           "Bip01 Spine", false, {}, time + 10.0f)) {
                    timed_effects_.push_back(std::move(*fx));
                }
                simulation_->play_sound(player->id(), "disciplines/obfuscate/obfuscate_unhidden.wav");
            }
            if (senses.take_cover_regained()) {
                simulation_->play_sound(player->id(), "disciplines/obfuscate/obfuscate_hidden.wav");
            }
        }
        // Bullets in flight: their trails (projectile_particles) where they are.
        std::set<std::uint32_t> flying;
        for (const game::NpcCombat::Bullet& b : npc_combat_.bullets()) {
            flying.insert(b.number);
            auto it = bullet_trails_.find(b.number);
            if (it == bullet_trails_.end()) {
                const auto index = b.particles.empty() ? std::nullopt : particles_->add(b.particles, b.position);
                if (!index) {
                    continue;
                }
                it = bullet_trails_.emplace(b.number, *index).first;
            }
            particles_->place(it->second, b.position, {});
        }
        for (const StuckBolt& b : stuck_bolts_) {
            flying.insert(b.number);
            if (const auto it = bullet_trails_.find(b.number); it != bullet_trails_.end()) {
                particles_->place(it->second, b.position, {});
            }
        }
        for (const PlayerBolt& b : player_bolts_) {
            flying.insert(b.number);
            auto it = bullet_trails_.find(b.number);
            if (it == bullet_trails_.end()) {
                const auto index = b.particles.empty() ? std::nullopt : particles_->add(b.particles, b.position);
                if (!index) {
                    continue;
                }
                it = bullet_trails_.emplace(b.number, *index).first;
            }
            particles_->place(it->second, b.position, {});
        }
        // A projectile gone: its trail gives off no more, and what it gave
        // off lives out its 10 s (CVampireProjectile's removal, 0x101ee7d0).
        for (auto it = bullet_trails_.begin(); it != bullet_trails_.end();) {
            if (!flying.contains(it->first)) {
                particles_->stop(it->second);
                CharacterEffect fx;
                fx.index = it->second;
                fx.until = time + 10.0f;
                fx.fixed = std::array<float, 3>{0, 0, 0}; // (Where it was left.)
                ending_effects_.push_back(std::move(fx));
                it = bullet_trails_.erase(it);
            } else {
                ++it;
            }
        }
        // The second Tzimisce creation's bolts: their trails
        // (Tzim2_launch_emitter) where they fly; a bolt gone, its trail
        // gives off no more and what it gave off lives out its 10 s
        // (CVampireProjectile's removal, 0x101ee7d0).
        std::set<std::uint32_t> bolts_flying;
        for (const game::TzimisceHeadClaw::Bolt& b : tzimisce_headclaw_.bolts()) {
            bolts_flying.insert(b.number);
            auto it = bolt_trails_.find(b.number);
            if (it == bolt_trails_.end()) {
                const auto index = particles_->add("Tzim2_launch_emitter", b.position);
                if (!index) {
                    continue;
                }
                it = bolt_trails_.emplace(b.number, *index).first;
            }
            particles_->place(it->second, b.position, {});
        }
        for (auto it = bolt_trails_.begin(); it != bolt_trails_.end();) {
            if (!bolts_flying.contains(it->first)) {
                particles_->stop(it->second);
                CharacterEffect fx;
                fx.index = it->second;
                fx.until = time + 10.0f;
                fx.fixed = std::array<float, 3>{0, 0, 0}; // (Where it was left.)
                ending_effects_.push_back(std::move(fx));
                it = bolt_trails_.erase(it);
            } else {
                ++it;
            }
        }
        // Ming Xiao's spits: their trails (their weapon's projectile_particles)
        // where they fly, and on whom they stick, where they are held; a spit
        // gone, what its trail gave off lives out its 10 s.
        std::set<std::uint32_t> spits_flying;
        for (const game::MingXiao::Spit& sp : ming_xiao_.spits()) {
            spits_flying.insert(sp.number);
            auto it = spit_trails_.find(sp.number);
            if (it == spit_trails_.end()) {
                const auto index = ming_xiao_.spit_particles().empty()
                                       ? std::nullopt
                                       : particles_->add(ming_xiao_.spit_particles(), sp.position);
                if (!index) {
                    continue;
                }
                it = spit_trails_.emplace(sp.number, *index).first;
            }
            particles_->place(it->second, sp.position, {});
        }
        for (auto it = spit_trails_.begin(); it != spit_trails_.end();) {
            if (!spits_flying.contains(it->first)) {
                particles_->stop(it->second);
                CharacterEffect fx;
                fx.index = it->second;
                fx.until = time + 10.0f;
                fx.fixed = std::array<float, 3>{0, 0, 0}; // (Where it was left.)
                ending_effects_.push_back(std::move(fx));
                it = spit_trails_.erase(it);
            } else {
                ++it;
            }
        }
        // *OpenBL's:* a burning bolt lights what is around it, flying or
        // stuck, while its trail burns (the original's fire trails light
        // nothing; docs/scripting/melee.md#burning-bolts). A flicker of a
        // fire's colour, renewed each frame under its own key, gone a
        // tenth of a second after the bolt. None without Combat Effects,
        // as the muzzle flashes' lights.
        if (combat_effects_) {
            const auto burning_light = [&](std::uint32_t number, const std::string& particles,
                                           const formats::Vec3& at) {
                if (particles != "crossbow_flame_emitter") {
                    return;
                }
                const float t = time * 9.0f + static_cast<float>(number % 97u);
                const float flicker = 0.85f + 0.1f * std::sin(t) + 0.05f * std::sin(t * 2.7f + 1.3f);
                dynamic_lights_.add({at[0], at[1], at[2]}, 150, 80, 30, 0, kBurningBoltRadius * flicker, 0.1f, 0.0f,
                                    time, render::kProjectileLightKey +
                                        static_cast<int>((number & 0x7fffffu) | ((number >> 8) & 0x800000u)));
            };
            for (const PlayerBolt& b : player_bolts_) {
                burning_light(b.number, b.particles, b.position);
            }
            for (const StuckBolt& b : stuck_bolts_) {
                burning_light(b.number, b.particles, b.position);
            }
            for (const game::NpcCombat::Bullet& b : npc_combat_.bullets()) {
                burning_light(b.number, b.particles, b.position);
            }
        }
        // Projectiles in flight drawn as their models (CVampireProjectile's
        // SetModel: the gun's projectile_model, bullet01.mdl unless it says;
        // the head's bolt.mdl), facing along their flight; the energy balls
        // (changball.mdl) facing as thrown. Each model's instances are kept
        // under numbers of their own below -1 and hidden when not in use.
        {
            std::map<std::string, std::vector<std::pair<formats::Vec3, formats::Vec3>>> flying;
            for (const game::NpcCombat::Bullet& b : npc_combat_.bullets()) {
                flying[b.model].emplace_back(b.position, b.direction);
            }
            for (const PlayerBolt& b : player_bolts_) {
                flying[b.model].emplace_back(b.position, b.direction);
            }
            for (const StuckBolt& b : stuck_bolts_) {
                flying[b.model].emplace_back(b.position, b.direction);
            }
            if (!tzimisce_headclaw_.bolts().empty() && simulation_->rules()) {
                const auto& defs = simulation_->rules()->item_defs;
                if (const auto def = defs.find(tzimisce_headclaw_.head_item()); def != defs.end()) {
                    for (const game::TzimisceHeadClaw::Bolt& b : tzimisce_headclaw_.bolts()) {
                        flying[def->second.projectile_model].emplace_back(b.position, b.direction);
                    }
                }
            }
            // The Chang brothers' energy balls: the item's playermodel
            // (changball.mdl), facing as thrown.
            if (!npc_combat_.balls().empty() && simulation_->rules()) {
                const auto& defs = simulation_->rules()->item_defs;
                if (const auto def = defs.find("item_w_chang_energy_ball"); def != defs.end()) {
                    for (const game::NpcCombat::EnergyBall& b : npc_combat_.balls()) {
                        flying[def->second.world_model].emplace_back(b.position, b.facing);
                    }
                }
            }
            if (props_ && (!flying.empty() || !projectile_models_.empty())) {
                for (auto& [model, ids] : projectile_models_) {
                    if (!flying.contains(model)) {
                        for (const std::int32_t id : ids) {
                            render::EntityState hide;
                            hide.hidden = true;
                            props_->set_entity_state(id, hide);
                        }
                    }
                }
                for (const auto& [model, shots] : flying) {
                    // (A model that does not load is not tried again.)
                    if (model.empty() || formats::normalize_game_path(model).ends_with("w_null.mdl") ||
                        unloadable_projectiles_.contains(model)) {
                        continue;
                    }
                    std::vector<std::int32_t>& ids = projectile_models_[model];
                    while (ids.size() < shots.size()) {
                        const std::int32_t id = next_projectile_model_--;
                        if (!props_->add_entity_model(id, model, {0, 0, 0}, {0, 0, 0})) {
                            unloadable_projectiles_.insert(model);
                            break;
                        }
                        ids.push_back(id);
                    }
                    for (std::size_t i = 0; i < ids.size(); ++i) {
                        render::EntityState state;
                        state.hidden = i >= shots.size();
                        if (!state.hidden) {
                            // Its x along the flight (forward, left, up as
                            // the columns, its place the fourth).
                            const auto& [at, dir] = shots[i];
                            const float flat = std::hypot(dir[0], dir[1]);
                            const formats::Vec3 left = flat > 1e-4f ? formats::Vec3{-dir[1] / flat, dir[0] / flat, 0}
                                                                    : formats::Vec3{0, 1, 0};
                            const formats::Vec3 up{dir[1] * left[2] - dir[2] * left[1],
                                                   dir[2] * left[0] - dir[0] * left[2],
                                                   dir[0] * left[1] - dir[1] * left[0]};
                            state.transform = std::array<float, 12>{dir[0], left[0], up[0], at[0],
                                                                    dir[1], left[1], up[1], at[1],
                                                                    dir[2], left[2], up[2], at[2]};
                        }
                        props_->set_entity_state(ids[i], state);
                    }
                }
            }
        }
        // Broken func_breakables' pieces (World::BreakModel, thrown and
        // moved as the client's temp entities: game::BreakShards), each
        // model and body's instances kept under numbers of their own below
        // -1 and hidden when not in use.
        {
            for (const sim::World::BreakModel& b : simulation_->take_break_models()) {
                if (!break_glass_brush(b)) {
                    break_shards_.add(b, time);
                }
            }
            const float dt = break_clock_ >= 0.0f && time >= break_clock_ ? time - break_clock_ : 0.0f;
            break_clock_ = time;
            // The temp entities' point trace (mask 0x200400b).
            break_shards_.step(dt, time, 800.0f /* sv_gravity */, [&](const formats::Vec3& a, const formats::Vec3& b) {
                const sim::Trace t = simulation_->trace(a, b, {0, 0, 0}, {0, 0, 0},
                                                        sim::contents::Solid | sim::contents::Window |
                                                            sim::contents::Grate | sim::contents::Moveable |
                                                            sim::contents::Monster);
                return game::BreakShards::Hit{t.start_solid ? 1.0f : t.fraction, t.normal};
            });
            if (props_ && (break_shards_.size() > 0 || !piece_models_.empty())) {
                std::map<std::pair<std::string, int>, std::vector<const game::BreakShards::Piece*>> shown;
                const std::vector<game::BreakShards::Piece> pieces = break_shards_.pieces();
                for (const game::BreakShards::Piece& p : pieces) {
                    if (!unloadable_projectiles_.contains(*p.model)) {
                        shown[{*p.model, p.body}].push_back(&p);
                    }
                }
                for (auto& [key, ids] : piece_models_) {
                    const auto it = shown.find(key);
                    for (std::size_t i = it == shown.end() ? 0 : it->second.size(); i < ids.size(); ++i) {
                        render::EntityState hide;
                        hide.hidden = true;
                        props_->set_entity_state(ids[i], hide);
                    }
                }
                for (const auto& [key, list] : shown) {
                    std::vector<std::int32_t>& ids = piece_models_[key];
                    while (ids.size() < list.size()) {
                        const std::int32_t id = next_projectile_model_--;
                        if (!props_->add_entity_model(id, key.first, {0, 0, 0}, {0, 0, 0}, key.second)) {
                            // (The flesh and ceiling gibs and the computer's are not in the game.)
                            unloadable_projectiles_.insert(key.first);
                            break;
                        }
                        ids.push_back(id);
                    }
                    for (std::size_t i = 0; i < ids.size() && i < list.size(); ++i) {
                        // Source's AngleMatrix of its angles, its place the fourth column.
                        const game::BreakShards::Piece& p = *list[i];
                        constexpr float kRad = 3.14159265f / 180.0f;
                        const float sp = std::sin(p.angles[0] * kRad), cp = std::cos(p.angles[0] * kRad);
                        const float sy = std::sin(p.angles[1] * kRad), cy = std::cos(p.angles[1] * kRad);
                        const float sr = std::sin(p.angles[2] * kRad), cr = std::cos(p.angles[2] * kRad);
                        render::EntityState state;
                        state.transform = std::array<float, 12>{
                            cp * cy, sr * sp * cy - cr * sy, cr * sp * cy + sr * sy, p.at[0],
                            cp * sy, sr * sp * sy + cr * cy, cr * sp * sy - sr * cy, p.at[1],
                            -sp,     sr * cp,                cr * cp,                p.at[2]};
                        state.alpha = p.alpha;
                        props_->set_entity_state(ids[i], state);
                    }
                }
            }
        }
        // Its slow on the player (OnProjectileImpact, 0x103c1d80): each
        // creature's Tzim2_player_emitter along the player's spine (attach
        // type 1, the bone's tree) and HUD_Tzim2_emitter in the middle of
        // the screen (14), removed at once as its slow ends (ClearSlow,
        // 0x103c2230). Kept alive half a second at a time.
        {
            const std::vector<sim::EntityId> slowing = tzimisce_headclaw_.slowing();
            const auto mine = [&](const std::vector<std::size_t>& fx, std::size_t index) {
                return std::find(fx.begin(), fx.end(), index) != fx.end();
            };
            for (const sim::EntityId creature : slowing) {
                std::vector<std::size_t>& fx = slow_effects_[creature];
                if (fx.empty()) {
                    constexpr std::int32_t kBody = render::CharacterRenderer::kPlayerBody;
                    if (auto body = start_effect("Tzim2_player_emitter", kBody, "Bip01 Spine", true, {},
                                                 time + 0.5f)) {
                        fx.push_back(body->index);
                        timed_effects_.push_back(std::move(*body));
                    }
                    if (auto hud = start_effect("HUD_Tzim2_emitter", kBody, "", false, {}, time + 0.5f,
                                                CharacterEffect::Screen::Center)) {
                        fx.push_back(hud->index);
                        timed_effects_.push_back(std::move(*hud));
                    }
                }
                for (CharacterEffect& e : timed_effects_) {
                    if (mine(fx, e.index)) {
                        e.until = time + 0.5f;
                    }
                }
            }
            for (auto it = slow_effects_.begin(); it != slow_effects_.end();) {
                if (std::find(slowing.begin(), slowing.end(), it->first) != slowing.end()) {
                    ++it;
                    continue;
                }
                for (auto e = timed_effects_.begin(); e != timed_effects_.end();) {
                    if (mine(it->second, e->index)) {
                        particles_->remove(e->index);
                        e = timed_effects_.erase(e);
                    } else {
                        ++e;
                    }
                }
                it = slow_effects_.erase(it);
            }
        }
        // The Chang brothers' energy balls (docs/scripting/melee.md#npcs-throwing):
        // the ball's trail (chang_projectile_emitter) where it flies, its
        // detonation (grenade_frag_emitter, its light and a screen shake:
        // amplitude 25, frequency 150, a second, within 256 units) where it
        // ends (below, with the other hits), and the charge in the
        // thrower's hand (chang_ball_charge_emitter on Bip01 R Hand) until it
        // leaves.
        std::set<std::uint32_t> balls_flying;
        for (const game::NpcCombat::EnergyBall& b : npc_combat_.balls()) {
            balls_flying.insert(b.number);
            auto it = ball_trails_.find(b.number);
            if (it == ball_trails_.end()) {
                const auto index = particles_->add("chang_projectile_emitter", b.position);
                if (!index) {
                    continue;
                }
                it = ball_trails_.emplace(b.number, *index).first;
            }
            particles_->place(it->second, b.position, {});
        }
        for (auto it = ball_trails_.begin(); it != ball_trails_.end();) {
            if (!balls_flying.contains(it->first)) {
                particles_->remove(it->second);
                it = ball_trails_.erase(it);
            } else {
                ++it;
            }
        }
        // The shakes the map asks for (env_shake; docs/scripting/props.md#shakes).
        for (const sim::World::Shake& s : simulation_->take_shakes()) {
            if (s.stop) {
                shake_ = game::ScreenShake();
            } else if (player && (s.in_air || player->on_ground())) {
                shake_.start({s.amplitude, s.frequency, s.duration, s.radius}, s.origin, player->eye(), fight_clock_);
            }
        }
        // Explosions' sights (params_explosion): their light and particles,
        // the particle file named as its definition ("particles/X.txt": X).
        for (const sim::World::ExplosionEffect& fx : simulation_->take_explosion_effects()) {
            if (fx.light && combat_effects_) { // TE_DynamicLight's gate (client.dll 0x10036142).
                dynamic_lights_.add({fx.origin[0], fx.origin[1], fx.origin[2]}, fx.r, fx.g, fx.b, fx.exponent, fx.radius,
                                    fx.seconds, fx.decay, time, render::kTempEntityLightKey);
            }
            if (!fx.particle.empty()) {
                std::string name = formats::normalize_game_path(fx.particle);
                if (name.starts_with("particles/")) {
                    name = name.substr(10);
                }
                if (name.ends_with(".txt")) {
                    name.resize(name.size() - 4);
                }
                if (const auto index = particles_->add(name, fx.origin)) {
                    timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No,
                                                             {0, 0, 0}, time + fx.particle_seconds});
                    timed_effects_.back().fixed = {fx.origin[0], fx.origin[1], fx.origin[2]};
                }
            }
            if (fx.light) {
                std::cout << "explosion at " << fx.origin[0] << " " << fx.origin[1] << " " << fx.origin[2] << "\n";
            }
        }
        // Particles following an entity (World::attach_particle; a haunted
        // prop's shake): at its middle (its body's) each frame; detached, or
        // the entity gone, stopped where it is, what it gave off finishing
        // (ending_effects_; *OpenBL's:* 5 s for one whose entity went).
        const auto middle = [&](sim::EntityId id) -> std::optional<std::array<float, 3>> {
            if (const sim::PhysicsProps::Body* b = simulation_->physics().body(id)) {
                return std::array<float, 3>{b->x[0], b->x[1], b->x[2]};
            }
            if (const sim::Entity* e = simulation_->entity(id); e && !e->removed()) {
                const formats::Vec3 p = e->position();
                return std::array<float, 3>{p[0], p[1], p[2]};
            }
            return std::nullopt;
        };
        const auto let_finish = [&](const AttachedEffect& a, float linger) {
            particles_->stop(a.index);
            ending_effects_.push_back(CharacterEffect{a.index, 0, {}, false, CharacterEffect::Screen::No, {0, 0, 0},
                                                      time + linger});
            ending_effects_.back().fixed = a.last;
        };
        // Discipline particles on a bone (a body blown apart: World::die),
        // stopped after their time, what they gave off finishing.
        for (const sim::World::BoneParticle& b : simulation_->take_bone_particles()) {
            if (auto started = start_effect(b.particle, static_cast<std::int32_t>(b.entity), b.bone, false, {},
                                            time + b.seconds, CharacterEffect::Screen::No, CharacterEffect::Fit::Bone)) {
                timed_effects_.push_back(std::move(*started));
            }
        }
        for (const sim::World::AttachedParticle& a : simulation_->take_attached_particles()) {
            if (a.detach) {
                if (const auto it = attached_effects_.find(a.key); it != attached_effects_.end()) {
                    let_finish(it->second, a.linger);
                    attached_effects_.erase(it);
                }
                continue;
            }
            const auto at = middle(a.entity);
            if (!at) {
                continue;
            }
            std::string name = formats::normalize_game_path(a.particle);
            if (name.starts_with("particles/")) {
                name = name.substr(10);
            }
            if (name.ends_with(".txt")) {
                name.resize(name.size() - 4);
            }
            if (const auto index = particles_->add(name, {(*at)[0], (*at)[1], (*at)[2]})) {
                attached_effects_[a.key] = AttachedEffect{*index, a.entity, *at};
            }
        }
        for (auto it = attached_effects_.begin(); it != attached_effects_.end();) {
            if (const auto at = middle(it->second.entity)) {
                it->second.last = *at;
                particles_->place(it->second.index, *at, particles::SystemPlacement{});
                ++it;
            } else {
                let_finish(it->second, 5.0f);
                it = attached_effects_.erase(it);
            }
        }
        for (const auto& [from, to] : npc_combat_.take_tracers()) {
            add_tracer(from, to, false, time);
        }
        // The shots' muzzle flash lights: the NPCs' and the player's since
        // the last frame, each where its model is posed now.
        for (const sim::EntityId id : npc_combat_.take_shooters()) {
            if (const sim::Entity* e = simulation_->entity(id)) {
                muzzle_shots_.push_back({static_cast<std::int32_t>(id), id, std::string(e->value("additionalequipment"))});
            }
        }
        for (const MuzzleShot& shot : std::exchange(muzzle_shots_, {})) {
            muzzle_light(shot, time);
        }
        // Where NPCs' shots met the world or a prop: the surface's impact
        // (norm, as the player's on the world: OpenBL's) and the bullet's hole.
        for (const game::NpcCombat::WorldHit& h : npc_combat_.take_world_hits()) {
            const sim::Entity* shooter = simulation_->entity(h.attacker);
            const std::string item = shooter ? std::string(shooter->value("additionalequipment")) : std::string();
            show_impact(surface_hit(h.trace), item, sim::ImpactOutcome::Norm);
            bullet_hole(h.trace, item);
        }
        for (const game::NpcCombat::WorldHit& h : tzimisce_headclaw_.take_world_hits()) {
            show_impact(surface_hit(h.trace), tzimisce_headclaw_.head_item(), sim::ImpactOutcome::Norm);
            bullet_hole(h.trace, tzimisce_headclaw_.head_item());
        }
        for (const game::NpcCombat::WorldHit& h : ming_xiao_.take_world_hits()) {
            show_impact(surface_hit(h.trace), ming_xiao_.spit_item(), sim::ImpactOutcome::Norm);
            bullet_hole(h.trace, ming_xiao_.spit_item());
        }
        for (const formats::Vec3& at : npc_combat_.take_bursts()) {
            // The detonation's light (0x103ef780's TE_DynamicLight): 255 180
            // 100, exponent 0, the ball's radius (256, its +0x910),
            // grenade_lighttime (3 s) and grenade_lightdecay (2000 a second).
            if (combat_effects_) {
                dynamic_lights_.add({at[0], at[1], at[2]}, 255, 180, 100, 0, game::NpcCombat::kBallRadius, 3.0f, 2000.0f,
                                    time, render::kTempEntityLightKey);
            }
            if (const auto index = particles_->add("grenade_frag_emitter", at)) {
                timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No,
                                                         {0, 0, 0}, time + 2.0f});
                timed_effects_.back().fixed = {at[0], at[1], at[2]};
            }
            if (player) {
                shake_.start({25.0f, 150.0f, 1.0f, game::NpcCombat::kBallRadius}, at, player->eye(), fight_clock_);
            }
            std::cout << "combat: an energy ball detonates at " << at[0] << " " << at[1] << " " << at[2] << "\n";
        }
        for (auto it = charge_effects_.begin(); it != charge_effects_.end();) {
            if (!npc_combat_.charging(it->first)) {
                particles_->remove(it->second.index);
                it = charge_effects_.erase(it);
            } else {
                place_effect(it->second);
                ++it;
            }
        }
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            if (!npc_combat_.charging(id) || charge_effects_.contains(id)) {
                continue;
            }
            if (auto fx = start_effect("chang_ball_charge_emitter", static_cast<std::int32_t>(id), "Bip01 R Hand", false,
                                       {}, -1.0f)) {
                charge_effects_.emplace(id, std::move(*fx));
            }
        }
        // Andrei's charge: Andrei_powerup_emitter in each hand from
        // CHARGE_INTO to the release, which kills them (KillBodyEmitters,
        // 0x103c7150: turned off, gone a tenth of a second later).
        for (auto it = andrei_glow_.begin(); it != andrei_glow_.end();) {
            if (!andrei_.charging(it->first)) {
                for (const CharacterEffect& fx : it->second) {
                    particles_->remove(fx.index);
                }
                it = andrei_glow_.erase(it);
            } else {
                for (const CharacterEffect& fx : it->second) {
                    place_effect(fx);
                }
                ++it;
            }
        }
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            if (!andrei_.charging(id) || andrei_glow_.contains(id)) {
                continue;
            }
            std::vector<CharacterEffect>& glow = andrei_glow_[id];
            for (const char* bone : {"Bip01 L Hand", "Bip01 R Hand"}) {
                if (auto fx = start_effect("Andrei_powerup_emitter", static_cast<std::int32_t>(id), bone, false, {}, -1.0f)) {
                    glow.push_back(std::move(*fx));
                }
            }
        }
        // Andrei's in hw_609_1 follow him until a new one of their kind
        // replaces them (andrei_blood_); gone with him.
        for (auto it = andrei_blood_fx_.begin(); it != andrei_blood_fx_.end();) {
            const sim::Entity* e = simulation_->entity(it->first.first);
            if (!e || e->removed()) {
                particles_->remove(it->second.index);
                it = andrei_blood_fx_.erase(it);
            } else {
                place_effect(it->second);
                ++it;
            }
        }
        // The player's own timed ones (a cast's Effect_Src_Instant: its
        // first-person particle in the view, its third-person one on the
        // body) in the view they belong to too, as the lasting ones are
        // (update_character_effects); not those set in the world (a flight,
        // a muzzle flash), which every view shows.
        const bool third_view = third_person_.body_visible();
        for (auto it = timed_effects_.begin(); it != timed_effects_.end();) {
            if (it->entity == render::CharacterRenderer::kPlayerBody && !it->fixed && !it->flight) {
                particles_->set_hidden(it->index, (it->screen != CharacterEffect::Screen::No) == third_view);
            }
            if (time > it->until && it->flight && !it->flight->dies_on_hit) {
                // Arrived, its particle not dying on the hit: it stops where
                // it is and what it gave off finishes (ending_effects_).
                particles_->stop(it->index);
                it->flight.reset();
                it->until = time + 10.0f;
                ending_effects_.push_back(std::move(*it));
                it = timed_effects_.erase(it);
                continue;
            }
            if (time > it->until) {
                particles_->remove(it->index);
                it = timed_effects_.erase(it);
                continue;
            }
            if (it->ramp) {
                const auto [from, to] = *it->ramp;
                it->rate = 1.0f - std::clamp((time - from) / std::max(to - from, 1e-3f), 0.0f, 1.0f);
            }
            if (it->flight) {
                // Along the straight line to where its target is now.
                const CharacterEffect::Flight& f = *it->flight;
                formats::Vec3 to = f.from;
                if (const sim::Player* p = simulation_->player(); p && f.target == p->id()) {
                    to = p->eye();
                } else if (const sim::Entity* e = simulation_->entity(f.target)) {
                    to = e->position();
                    to[2] += 48.0f;
                }
                const float t = f.end > f.start ? std::clamp((time - f.start) / (f.end - f.start), 0.0f, 1.0f) : 1.0f;
                it->fixed = {f.from[0] + (to[0] - f.from[0]) * t, f.from[1] + (to[1] - f.from[1]) * t,
                             f.from[2] + (to[2] - f.from[2]) * t};
                // (place_effect leaves a fixed one where it is: this one moves.
                // Unplaced, it stayed at the map's origin, where it was made.)
                particles_->place(it->index, *it->fixed, particles::SystemPlacement{});
            }
            place_effect(*it);
            ++it;
        }
    }
    // Potence on a blow (docs/scripting/disciplines.md#potence): the
    // victim's D_Potence_Hit-N_Emitter where it was struck for 10 seconds,
    // with its sound and a flash of light; a killing blow also the deathblow's two emitters (at
    // its Bip01 Spine2 and at its feet) and rules.txt's screen shake.
    void potence_blow(const sim::Player& player, sim::EntityId id, const formats::Vec3& struck, int hit) {
        const sim::Entity* e = simulation_->entity(id);
        if (!e) {
            return;
        }
        const float now = simulation_clock_.value_or(0.0f);
        const auto npc = static_cast<std::int32_t>(id);
        const formats::Vec3 at = e->position();
        const formats::Vec3 offset{struck[0] - at[0], struck[1] - at[1], struck[2] - at[2]};
        if (auto fx = start_effect("D_Potence_Hit-" + std::to_string(hit) + "_Emitter", npc, {}, false, offset,
                                   now + 10.0f)) {
            timed_effects_.push_back(std::move(*fx));
        }
        simulation_->play_sound(id, hit == 4 ? "disciplines/potence/melee_hit_deathblow.wav"
                                             : "disciplines/potence/melee_hit.wav");
        // te->DynamicLight: 200, 200, 255, radius 500, half a second, losing
        // 100 a second; none without Combat Effects (client.dll 0x10036142).
        if (combat_effects_) {
            dynamic_lights_.add({struck[0], struck[1], struck[2]}, 200, 200, 255, 0, 500.0f, 0.5f, 100.0f, now,
                                render::kTempEntityLightKey);
        }
        if (hit != 4) {
            return;
        }
        if (auto fx = start_effect("D_Potence_DeathBlow_Emitter", npc, "Bip01 Spine2", false, {}, now + 10.0f)) {
            timed_effects_.push_back(std::move(*fx));
        }
        if (auto fx = start_effect("D_Potence_DeathBlow2_Emitter", npc, {}, false, {}, now + 10.0f)) {
            timed_effects_.push_back(std::move(*fx));
        }
        if (const sim::Character* me = player.character()) {
            const sim::HealthRules& r = me->rules().health;
            // Started at the player, who feels all of it.
            shake_.start({r.potence_shake_amplitude, r.potence_shake_frequency, r.potence_shake_duration,
                          r.potence_shake_radius},
                         player.eye(), player.eye(), fight_clock_);
        }
    }
    std::map<sim::EntityId, formats::Vec3> dying_; // Killed, and how fast thrown.
    // Burnings to ash not yet drawn (the player's body not yet made), and
    // when they began.
    std::vector<std::pair<sim::World::Burning, float>> burnings_waiting_;
    std::map<sim::EntityId, game::Ragdoll> ragdolls_;
    std::map<sim::EntityId, Bleeder> bleeders_; // OpenBL's lasting blood.
    game::BloodPools blood_pools_;
    game::BloodMarks blood_marks_;
    sim::EntityId fed_on_ = sim::kNoEntity; // Who the player feeds on (lasting blood's mouth).
    const render::MaterialSystem* blood_materials_of_ = nullptr;
    std::array<const render::RenderMaterial*, game::kBloodPoolVariants> blood_materials_{};
    std::map<std::string, std::shared_ptr<const formats::MdlFile>> hitbox_models_;
    std::optional<float> ragdoll_clock_;
    // The player's melee weapon (docs/scripting/melee.md#the-players-weapons):
    // its attacks for the body (by its anim_prefix in capitals, or that
    // plural), its dice and rate, and its wield model. False if the body
    // has none of its attacks.
    // The bare hands' weapons: the fists and the claws that take their place.
    static bool bare_hands(std::string_view item) {
        return formats::iequals(item, "item_w_fists") || formats::iequals(item, "item_w_claws") ||
               formats::iequals(item, "item_w_claws_protean4") || formats::iequals(item, "item_w_claws_protean5");
    }
    // What is in hand follows what the character may wield
    // (CBaseCombatCharacter::Inventory_Wield_Update, vampire.dll 0x10335b80,
    // run as trait effects come and go; docs/scripting/melee.md#claws).
    // Protean 2 and up and a frenzy take the fists, give the claws and set
    // the Clawed_Form table, which nothing else passes, not even the empty
    // hands: whatever was held, the claws come out (the heaviest weapon that
    // may be wielded). When they go, what was held before comes back.
    // *OpenBL's:* the original asks its last-weapon slot then, and failing
    // that takes the heaviest weapon carried (a gun before a blade before
    // the fists); what the slot holds by then is not traced.
    void wield_update(sim::Player& player) {
        const sim::Character* c = player.character();
        if (!c || fighter_.current()) {
            return; // A blow under way keeps its weapon to its end.
        }
        const auto usable = [&](const std::string& item) {
            const auto had = c->items.find(item);
            return had != c->items.end() && had->second > 0 && c->can_wield(item);
        };
        const bool hands_ok = c->can_wield("item_w_unarmed");
        const bool gun_ok = !gun_ready_ || usable(readied_gun_);
        const bool melee_ok = usable(wielded_);
        const bool empty_ok = gun_ready_ || fists_ || hands_ok;
        if (gun_ok && melee_ok && empty_ok) {
            return;
        }
        const auto restore = std::exchange(held_before_, std::nullopt);
        if (restore && usable(restore->melee) && (restore->kind != 2 || usable(restore->gun)) &&
            (restore->kind != 0 || hands_ok)) {
            // Back as it was: the melee weapon chosen, and what was in hand.
            wield(restore->melee);
            gun_ready_ = false;
            fists_ = restore->kind == 1;
            if (restore->kind == 2 && ready_gun(restore->gun)) {
                readied_gun_ = restore->gun;
            }
            camera_mode_.wield(gun_ready_ ? game::CameraClass::Ranged : game::CameraClass::Melee);
            if (!gun_ready_ && !fists_) {
                camera_mode_.set_third_person(false);
            }
            if (characters_) {
                characters_->set_player_weapon(gun_ready_ ? gun_model_ : fists_ ? wield_model_ : std::string());
            }
            std::cout << "wield: back to " << (gun_ready_ ? readied_gun_ : fists_ ? wielded_ : std::string("empty hands"))
                      << "\n";
            return;
        }
        if (hands_ok && gun_ok) {
            // Only the melee weapon chosen is gone (sold, taken by a
            // script): the fists in its place, the hand as it was.
            if (wield(usable("item_w_fists") ? std::string("item_w_fists") : c->next_best_weapon()) && characters_ && fists_) {
                characters_->set_player_weapon(wield_model_);
            }
            return;
        }
        const std::string best = c->next_best_weapon();
        const auto def = simulation_->rules()->item_defs.find(best);
        if (best.empty() || def == simulation_->rules()->item_defs.end()) {
            return;
        }
        if (!restore) {
            held_before_ = HeldBefore{gun_ready_ ? 2 : fists_ ? 1 : 0, wielded_, gun_ready_ ? readied_gun_ : std::string()};
        } else {
            held_before_ = restore; // Still not to be had back: kept.
        }
        knockdown_.reset(); // The moves change under a knockdown's animations: it ends.
        if (sim::ranged_item(def->second) && ready_gun(best)) {
            readied_gun_ = best;
            fists_ = false;
            camera_mode_.wield(game::CameraClass::Ranged);
            if (characters_) {
                characters_->set_player_weapon(gun_model_);
            }
        } else if (wield(best)) {
            gun_ready_ = false;
            // The claws come out whatever was held; a weapon lost from an
            // empty or a readied hand leaves the hand as it was.
            fists_ = fists_ || !hands_ok || !gun_ok;
            if (fists_) {
                camera_mode_.wield(game::CameraClass::Melee);
            }
            if (characters_) {
                characters_->set_player_weapon(fists_ ? wield_model_ : std::string());
            }
            if (fists_) {
                sim::play_item_sound(*simulation_, best, "deploy", player.id());
            }
        }
        std::cout << "wield: " << best << (hands_ok ? "" : " (nothing else may be held)") << "\n";
    }
    bool wield(const std::string& name) {
        const auto& items = simulation_->rules()->item_defs;
        const auto item = items.find(name);
        if (item == items.end() || item->second.activations.empty() || item->second.anim_prefix.empty()) {
            return false;
        }
        std::string prefix = item->second.anim_prefix;
        for (char& ch : prefix) {
            ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
        }
        for (const std::string& suffix : {prefix, prefix + "S"}) {
            game::MeleeMoves moves = game::MeleeMoves::load(gfs_, moves_model(), suffix);
            if (moves.ground().empty()) {
                continue;
            }
            if (fighter_.current() || knockdown_) {
                retired_moves_.push_back(std::move(melee_moves_));
            }
            melee_moves_ = std::move(moves);
            const auto& activation = item->second.activations.front();
            melee_weapon_ = sim::MeleeWeapon::from_activation(activation);
            if (const std::string_view rate = formats::vdata_field(activation, "Attack_Rate"); !rate.empty()) {
                fighter_.attack_rate = static_cast<float>(std::atof(std::string(rate).c_str()));
            }
            wielded_ = name;
            const bool woman = player_female_;
            wield_model_ = woman && !item->second.wield_model_f.empty() ? item->second.wield_model_f
                                                                        : item->second.wield_model_m;
            if (formats::normalize_game_path(wield_model_).ends_with("w_null.mdl")) {
                wield_model_.clear();
            }
            return true;
        }
        return false;
    }
    // The player tries to feed on `victim` (docs/scripting/feeding.md); fed,
    // the embrace's animation and its camera begin. A victim fighting
    // resists, unless it cowers (the original's mesmerized, disoriented and
    // lost wait for those disciplines).
    bool begin_feed(sim::Player& player, sim::EntityId victim, float view_yaw) {
        // One held by a power (entranced, mesmerized) does not resist either
        // (the original's mesmerized, disoriented and lost).
        const bool resists = npc_combat_.fighting(victim) &&
                             npc_reactions_.state(victim) != game::NpcReactions::State::Cowering &&
                             !discipline_victims_.held(victim);
        const sim::FeedAttempt a = sim::attempt_feed(*simulation_, player, victim, resists, melee_rng_);
        std::cout << "feed: " << static_cast<int>(a) << "\n";
        if (a != sim::FeedAttempt::Fed) {
            return false;
        }
        npc_combat_.interrupt(victim);
        feed_animation_.start(*simulation_, npc_actions_, player, body_model_, victim, fight_clock_);
        begin_feed_view(player, view_yaw, false);
        return true;
    }
    // The embrace's camera from now on: the feeding's or the seduction's,
    // from the eyes and the view's yaw.
    void begin_feed_view(const sim::Player& player, float view_yaw, bool seduced) {
        if (!feed_view_held_) {
            fed_in_third_person_ = camera_mode_.third_person();
        }
        feed_view_held_ = true;
        feed_started_ = fight_clock_;
        feed_eye_ = player.eye();
        feed_yaw_ = view_yaw;
        seduced_ = seduced;
        camera_mode_.set_third_person(true);
    }
    // The Beast at the controls (the original's npc_VFrenzyShadow and its
    // SCHED_VFRENZYSHADOW_FEED; docs/scripting/frenzy.md): the nearest NPC
    // alive within the shadow's box (sim::frenzy_prey: 1024 units each way
    // across, 128 up and down, where the NPC is now) is run at, the view
    // swung onto it; in reach it
    // is fed on or, when it cannot be (a vampire, one that fights the player
    // off), struck, the feed tried again each second. With no one near the
    // player stands (the shadow's hunt is not built).
    void frenzy_drive(sim::Player& player, viewer::Camera& camera, sim::UserCommand& cmd, float dt) {
        const auto alive = [&](sim::EntityId id) {
            const sim::Entity* e = simulation_->entity(id);
            const sim::Character* c = e ? simulation_->character(id) : nullptr;
            return e && !e->removed() && !e->hidden() && sim::npc_character_class(e->classname()) && c &&
                   !sim::dead(*c);
        };
        const formats::Vec3 at = player.feet();
        if (frenzy_target_ != sim::kNoEntity && !alive(frenzy_target_)) {
            frenzy_target_ = sim::kNoEntity;
        }
        if (frenzy_target_ == sim::kNoEntity) {
            float best = std::numeric_limits<float>::max();
            for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
                if (!sim::frenzy_prey(*simulation_, player, id)) {
                    continue;
                }
                if (const auto it = frenzy_unreachable_.find(id);
                    it != frenzy_unreachable_.end() && it->second > fight_clock_) {
                    continue;
                }
                // Where it is now: until 2026-12-21 its map origin, so the
                // Beast ran at the spots NPCs had walked away from and
                // clawed the furniture and walls in the way.
                const formats::Vec3 o = simulation_->entity(id)->position();
                const float dx = o[0] - at[0], dy = o[1] - at[1], dz = o[2] - at[2];
                if (const float d2 = dx * dx + dy * dy + dz * dz; d2 < best) {
                    best = d2;
                    frenzy_target_ = id;
                }
            }
            if (frenzy_target_ != sim::kNoEntity) {
                const sim::Entity* e = simulation_->entity(frenzy_target_);
                std::cout << "frenzy: at " << (e->targetname().empty() ? e->classname() : e->targetname()) << "\n";
                frenzy_strikes_ = false;
                frenzy_near_since_ = fight_clock_;
                frenzy_closest_ = std::numeric_limits<float>::max();
                frenzy_closer_at_ = fight_clock_;
                frenzy_way_.clear();
                frenzy_avoid_ = {};
                frenzy_passed_.reset();
            }
        }
        if (player.feeding() != sim::kNoEntity || feed_animation_.active() || fighter_.current()) {
            frenzy_closer_at_ = fight_clock_;
            frenzy_leg_at_ = fight_clock_;
            return; // Held by the embrace, or the blow under way.
        }
        cmd.forward = 0;
        cmd.side = 0;
        cmd.jump = false;
        cmd.crouch = false;
        cmd.walk = false;
        if (frenzy_target_ == sim::kNoEntity) {
            // No one to turn on: the shadow stands alert
            // (SCHED_TROIKA_ALERT_WAIT, TASK_RUN_DISPOSITION 5), and a noise
            // interrupts it (COND_INVESTIGATE_SOUND): ALERT_TURN_TO_SOUND,
            // the look at it. *OpenBL's:* any noise not the player's own
            // that reaches the player's ears (its volume, the world between
            // stopping an occludable one); the shadow's investigate_mode and
            // the walks of the higher alert levels are not read.
            const formats::Vec3 ear = player.eye();
            for (const sim::Noise& n : simulation_->perception().noises()) {
                if (n.player || n.owner == player.id() || n.time <= frenzy_heard_) {
                    continue;
                }
                const float dx = n.origin[0] - ear[0], dy = n.origin[1] - ear[1], dz = n.origin[2] - ear[2];
                if (dx * dx + dy * dy + dz * dz > n.volume * n.volume) {
                    continue;
                }
                if (n.occludable) {
                    const sim::Trace t = simulation_->trace(n.origin, ear, {0, 0, 0}, {0, 0, 0},
                                                            sim::contents::Solid | sim::contents::Moveable, player.id());
                    if (t.fraction < 1 && !t.start_solid) {
                        continue;
                    }
                }
                if (!frenzy_noise_) {
                    std::cout << "frenzy: turns to a noise\n";
                }
                frenzy_heard_ = n.time;
                frenzy_noise_ = n.origin;
            }
            if (frenzy_noise_) {
                const formats::Vec3& to = *frenzy_noise_;
                const float yaw = std::atan2(to[1] - at[1], to[0] - at[0]) * 57.29577951308232f;
                const float turn = std::clamp(std::remainder(yaw - camera.yaw, 360.0f), -540.0f * dt, 540.0f * dt);
                camera.yaw = std::remainder(camera.yaw + turn, 360.0f);
                cmd.yaw = camera.yaw;
                if (std::abs(std::remainder(yaw - camera.yaw, 360.0f)) < 1.0f) {
                    frenzy_noise_.reset(); // Faced: done.
                }
            }
            return;
        }
        frenzy_noise_.reset();
        const formats::Vec3 o = simulation_->entity(frenzy_target_)->position();
        const float dx = o[0] - at[0], dy = o[1] - at[1], dz = o[2] - at[2];
        const float dist = std::sqrt(dx * dx + dy * dy);
        // In reach only on its own level: one 128 units up on a balcony,
        // over the player's head, was clawed at through the ceiling.
        constexpr float kLevel = 48.0f;
        const bool level = std::abs(dz) <= kLevel;
        // *OpenBL's:* one the player has come no closer to in two seconds,
        // short of striking it, is let be for three and the next nearest
        // taken, as the shadow's AI passes over the enemies it found no way
        // to (BestEnemy's reachable first); with none other the player
        // stands. Until 2026-12-21 the player ground on into the furniture.
        if (const float d3 = std::hypot(dist, dz); d3 < frenzy_closest_ - 16.0f) {
            frenzy_closest_ = d3;
            frenzy_closer_at_ = fight_clock_;
        } else if (!(dist <= 90.0f && level) && fight_clock_ - frenzy_closer_at_ > 2.0f) {
            const sim::Entity* e = simulation_->entity(frenzy_target_);
            std::cout << "frenzy: no way to " << (e->targetname().empty() ? e->classname() : e->targetname()) << "\n";
            frenzy_unreachable_[frenzy_target_] = fight_clock_ + 3.0f;
            frenzy_target_ = sim::kNoEntity;
            frenzy_way_.clear();
            return;
        }
        // The way there: straight when clear, else an NPC's through the
        // nav graph's nodes (docs/formats/ai_graphs.md), planned again each
        // second or as the prey moves; nodes passed once reached or once
        // the one after is in a straight line.
        formats::Vec3 goal = o;
        const game::NavGraph* graph = npc_combat_.graph();
        if (graph && (dist > 48.0f || !level) && !game::NavGraph::clear(*simulation_, player.id(), at, o)) {
            const bool moved = std::hypot(o[0] - frenzy_planned_[0], o[1] - frenzy_planned_[1]) > 64.0f;
            if (frenzy_way_.empty() || fight_clock_ >= frenzy_replan_ || moved) {
                frenzy_way_ =
                    graph->path(*simulation_, player.id(), at, o, frenzy_avoid_.empty() ? nullptr : &frenzy_avoid_);
                frenzy_replan_ = fight_clock_ + 1.0f;
                frenzy_planned_ = o;
                frenzy_passed_.reset();
            }
            while (frenzy_way_.size() > 1 &&
                   (std::hypot(frenzy_way_[0][0] - at[0], frenzy_way_[0][1] - at[1]) < 16.0f ||
                    game::NavGraph::clear(*simulation_, player.id(), at, frenzy_way_[1]))) {
                frenzy_passed_ = frenzy_way_.front();
                frenzy_way_.erase(frenzy_way_.begin());
            }
            if (!frenzy_way_.empty()) {
                goal = frenzy_way_.front();
            }
            // A node it has come no closer to in three quarters of a second
            // is on a link the graph's human hull walks and the player's,
            // six units wider, does not (one in sm_asylum_1): that link (or,
            // as the way's first, the node) is kept off the ways planned
            // after, until the next prey, as an NPC keeps off what it found
            // it could not walk.
            if (goal != o) {
                const float d = std::hypot(goal[0] - at[0], goal[1] - at[1]);
                if (goal != frenzy_leg_) {
                    frenzy_leg_ = goal;
                    frenzy_leg_best_ = d;
                    frenzy_leg_at_ = fight_clock_;
                } else if (d < frenzy_leg_best_ - 4.0f) {
                    frenzy_leg_best_ = d;
                    frenzy_leg_at_ = fight_clock_;
                } else if (fight_clock_ - frenzy_leg_at_ > 0.75f) {
                    if (frenzy_passed_) {
                        frenzy_avoid_.links.emplace_back(*frenzy_passed_, goal);
                    } else {
                        frenzy_avoid_.starts.push_back(goal);
                    }
                    std::cout << "frenzy: kept off the way to " << goal[0] << " " << goal[1] << " " << goal[2] << "\n";
                    frenzy_way_.clear();
                    frenzy_leg_ = {};
                }
            }
        } else {
            frenzy_way_.clear();
        }
        const float yaw = std::atan2(goal[1] - at[1], goal[0] - at[0]) * 57.29577951308232f;
        // The view swings onto it, 540 degrees a second at most.
        const float turn = std::clamp(std::remainder(yaw - camera.yaw, 360.0f), -540.0f * dt, 540.0f * dt);
        camera.yaw = std::remainder(camera.yaw + turn, 360.0f);
        cmd.yaw = yaw;
        // On the way it always runs: by the prey's distance alone, the
        // player stood under one on the floor above.
        cmd.forward = goal != o || dist > 40.0f ? 1.0f : 0.0f;
        if (cmd.forward > 0.0f) {
            // The shadow runs at its run's own pace (frenzy_aggressive_run,
            // 193 units a second), and the player copies its place.
            const float r = yaw / 57.29577951308232f;
            cmd.driven = std::array<float, 2>{std::cos(r) * kFrenzyRun, std::sin(r) * kFrenzyRun};
        }
        if (dist > 90.0f || goal != o || !level) {
            frenzy_near_since_ = fight_clock_;
            return;
        }
        // Within the feed's reach (its victim is found 32 units before the
        // eyes) it is fed on, tried once a second; refused, it is struck
        // from then on, the lunge from farther off. One that keeps out of
        // the embrace's reach for over a second and a half is lunged at too.
        if (dist <= 44.0f && fight_clock_ - frenzy_tried_ >= 1.0f) {
            frenzy_tried_ = fight_clock_;
            if (begin_feed(player, sim::find_feed_victim(*simulation_, player, 0.0f, yaw), yaw)) {
                // The feed ends the frenzy at once, and is the frenzy's: it
                // cannot be let go (docs/scripting/frenzy.md#the-feed).
                simulation_->frenzy().fed(*simulation_);
                std::cout << "frenzy: feeds, and ends\n";
                return;
            }
            frenzy_strikes_ = true;
        }
        if (frenzy_strikes_ || (dist > 44.0f && fight_clock_ - frenzy_near_since_ > 1.5f)) {
            // One of ACT_ATTACK_FRENZY's three, by their weights (33 each:
            // SelectWeightedSequence), at the fists' rate.
            const auto attacks = melee_moves_.of_activity("ACT_ATTACK_FRENZY");
            if (attacks.empty()) {
                if ((fighter_.current() || player_clock_ - frenzy_attacked_ >= fighter_.attack_rate) &&
                    fighter_.attack(melee_moves_, dist > 48.0f ? game::buttons::Forward : 0u, !player.on_ground(),
                                    player_clock_)) {
                    frenzy_attacked_ = player_clock_;
                }
            } else if (!fighter_.current() && player_clock_ - frenzy_attacked_ >= fighter_.attack_rate) {
                const game::MeleeAttack* a =
                    attacks[std::uniform_int_distribution<std::size_t>(0, attacks.size() - 1)(melee_rng_)];
                fighter_.start(*a, player_clock_);
                frenzy_attacked_ = player_clock_;
            }
            simulation_->perception().note_player_action(sim::kObfuscateAttacking);
        }
    }
    // The player thrown (a flying knockback, a blast): off the ground at
    // `velocity`, playing `into` (an ACT_KNOCKBACK_FLYING_INTO_* reaction)
    // facing square to `from`, then the flight's loop in the air and the
    // landing once down; false without the animations (nothing done).
    bool throw_player(sim::Player& player, const formats::Vec3& velocity, const formats::Vec3& from,
                      const std::string& into_name) {
        const game::MeleeAttack* into = melee_moves_.reaction(into_name);
        const game::MeleeAttack* idle = melee_moves_.reaction("ACT_KNOCKBACK_FLYING_IDLE");
        const game::MeleeAttack* land = melee_moves_.reaction("ACT_KNOCKBACK_FLYING_LAND");
        if (!into || !idle || !land) {
            return false;
        }
        const formats::Vec3 at = player.feet();
        const game::StruckSide side = game::struck_side(at, player.facing(), from);
        player.launch(velocity);
        fighter_.stop();
        knockdown_ = Knockdown{fight_clock_, ++knockdown_number_, into, idle, land, game::struck_yaw(at, from, side)};
        return true;
    }
    // An attack with `item` as onlookers see it (docs/scripting/reactions.md):
    // the item's CriminalLevel (the fists' 1). A kill is the sim's act of 4
    // (World::hurt_npc, CNPC_VPlayerController::Event_TookLife).
    void criminal_attack(const std::string& item) {
        const auto& items = simulation_->rules()->item_defs;
        const auto it = items.find(item);
        int level = it != items.end() ? it->second.criminal_level : 0;
        if (level <= 0 && item == "item_w_fists") {
            level = 1;
        }
        if (level > 0) {
            simulation_->criminal_act(level, -1, item);
        }
    }
    // A discipline used at `level`: Protean's supernatural acts (1, 2, 2, 4,
    // 5 by level; 0x1017e840); the others are not acts the original counts
    // from the player's own powers.
    // The power of `discipline` at `level` aimed at others (the first so
    // named and levelled in the files: the ones cast back come after).
    const formats::DisciplineTarget* targeted_power(std::string_view discipline, int level) const {
        for (const formats::DisciplineTarget& t : simulation_->rules()->discipline_targets) {
            if (t.level == level && formats::iequals(t.discipline, discipline)) {
                return &t;
            }
        }
        return nullptr;
    }
    const formats::DisciplineBlock* hit_table(const sim::DisciplineHit& h) const {
        for (const formats::DisciplineTarget& t : simulation_->rules()->discipline_targets) {
            if (formats::iequals(t.internal_name, h.power)) {
                return t.hit(h.table);
            }
        }
        return nullptr;
    }
    // The player casts the power shown at whoever the view is on
    // (docs/scripting/disciplines.md#powers-aimed-at-others).
    void cast_targeted(sim::Player& player, const viewer::Camera& camera, const std::string& discipline, int level) {
        const formats::DisciplineTarget* power = targeted_power(discipline, level);
        if (!power) {
            std::cout << discipline << " " << level << ": no such power\n";
            return;
        }
        const sim::EntityId target = formats::iequals(power->affects, "Self")
                                         ? player.id()
                                         : sim::find_discipline_target(*simulation_, player, -camera.pitch,
                                                                       camera.yaw, power->range);
        const sim::UseOutcome outcome =
            simulation_->discipline_hits().use(*simulation_, player, *power, target, melee_rng_);
        const char* said = outcome == sim::UseOutcome::Used         ? "cast"
                           : outcome == sim::UseOutcome::NoTarget   ? "no one in view"
                           : outcome == sim::UseOutcome::Recovering ? "not yet"
                                                                    : "not enough blood";
        std::cout << power->name << ": " << said;
        if (const sim::Entity* e = target != sim::kNoEntity ? simulation_->entity(target) : nullptr) {
            std::cout << " (" << (e->targetname().empty() ? e->classname() : e->targetname()) << ")";
        }
        std::cout << "\n";
        if (outcome == sim::UseOutcome::Used) {
            cast_fx_ = power;
        }
    }
    // A power's particles and sounds (Effect_Src_Instant, Effect_Src_Hit,
    // Effect_Tgt_Hit and the ends') on `on`: a bone's, the bone tree's or
    // the screen's (the caster's only), kept to the hit's end (world time
    // `world_until`; below 0, a few seconds), an env_particle's a few seconds.
    // `kept`: its lasting particles are shown elsewhere while what they
    // belong to lasts (update_character_effects): only the one-shots here.
    // `hit`: the hit whose Effect_Tgt_Hit this is; its lasting particles end
    // with it.
    void play_discipline_fx(const formats::DisciplineBlock& fx, sim::EntityId on, double world_until, float time,
                            bool kept = false, const sim::DisciplineHit* hit = nullptr) {
        const sim::Player* p = simulation_->player();
        const bool mine = p && on == p->id();
        const std::int32_t body = mine ? render::CharacterRenderer::kPlayerBody : static_cast<std::int32_t>(on);
        const float until =
            world_until < 0 ? time + 4.0f : time + static_cast<float>(std::max(0.0, world_until - simulation_->time()));
        for (const formats::DisciplineTargetParticle& part : fx.particles) {
            if (part.first_person && !mine) {
                continue;
            }
            if (kept && !formats::iequals(part.entity, "env_particle")) {
                continue;
            }
            std::string type = part.attach_type;
            std::transform(type.begin(), type.end(), type.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            const bool tree = type.starts_with("bonetree");
            const auto screen = type == "screencenter"   ? CharacterEffect::Screen::Center
                                : type == "screenborder" ? CharacterEffect::Screen::Border
                                                         : CharacterEffect::Screen::No;
            const bool one_shot = formats::iequals(part.entity, "env_particle");
            // Placed as the lasting ones are (update_character_effects): a
            // bone's at the centre of its hitbox (attach type Bone,
            // client.dll 0x100af150), not at the bone's origin, which put
            // Trance's crown, 62 below the head, under the floor.
            const auto fit = tree || screen != CharacterEffect::Screen::No ? CharacterEffect::Fit::BoneOrigin
                                                                           : CharacterEffect::Fit::Bone;
            if (auto e = start_effect(part.name, body, tree ? std::string("Bip01") : part.attach_name, tree, {},
                                      one_shot ? time + 4.0f : until, screen, fit)) {
                if (hit && !one_shot) {
                    e->hit = std::pair{hit->power, hit->until};
                }
                timed_effects_.push_back(std::move(*e));
            }
        }
        for (const std::string& sound : fx.sounds) {
            simulation_->play_sound(on, sound);
        }
    }
    void discipline_act(const std::string& discipline, int level) {
        if (discipline == "Protean" && level >= 1) {
            static constexpr int kProtean[5] = {1, 2, 2, 4, 5};
            const int act = kProtean[std::clamp(level, 1, 5) - 1];
            // The act while it lasts is the sim's, at each step
            // (sim::discipline_acts). The transformation seen from where it happened, a static act
            // of the level's worth of seconds (0x101f8b81; reactions.md).
            if (const sim::Player* p = simulation_->player()) {
                simulation_->reactions().add_static_act(
                    {true, p->feet(), act, simulation_->time() + act, p->id(), p->id()});
            }
        }
    }
    // What is in hand now: 1 a melee weapon (its item), 2 a gun, 0 the hands.
    std::pair<int, std::string> in_hand() const {
        return gun_ready_ ? std::pair{2, readied_gun_} : fists_ ? std::pair{1, wielded_} : std::pair{0, std::string()};
    }
    // The weapon put away (holster): the hands, the view back from a melee
    // weapon's third person.
    void put_away() {
        if (!gun_ready_ && !fists_) {
            return;
        }
        // The empty hands are an item too (item_w_unarmed), which the clawed
        // form cannot hold: the claws stay out.
        if (const sim::Player* p = simulation_->player(); p && p->character() && !p->character()->can_wield("item_w_unarmed")) {
            return;
        }
        last_held_ = in_hand();
        if (fists_) {
            camera_mode_.set_third_person(false);
        }
        gun_ready_ = false;
        fists_ = false;
        if (characters_) {
            characters_->set_player_weapon({});
        }
        std::cout << "holstered\n";
    }
    // A gun with no rounds in it or carried, its attack time passed and no
    // attack, secondary or reload held (ReloadOrSwitchWeapons, inlined in
    // ItemPostFrame, vampire.dll 0x102540d4; item_flags 4 would keep it,
    // and no item sets it): the game rules' next best weapon is taken
    // (SwitchToNextBestWeapon, GetNextBestWeapon 0x101413e0). That is
    // another weapon as heavy, failing that the heaviest, that has
    // ammunition (HasAnyAmmo: a gun with rounds in it or carried) and may be
    // wielded. Every gun and thrown weapon weighs 3, the melee weapons 2,
    // the fists 1. The gun's next attack is then 0.3 s on. Nothing to take:
    // it stays in hand.
    void switch_from_empty(sim::Player& player) {
        const sim::Character* c = player.character();
        if (!c) {
            return;
        }
        const auto& items = simulation_->rules()->item_defs;
        const std::string best = c->next_best_weapon(readied_gun_, [&](const std::string& item) {
            const auto def = items.find(item);
            if (def == items.end() || !sim::ranged_item(def->second)) {
                return true; // No ammunition to run out of (a thrown weapon's is itself).
            }
            const auto loaded = c->magazines.find(item);
            const auto carried = c->ammo.find(item);
            return loaded == c->magazines.end() || loaded->second > 0 || (carried != c->ammo.end() && carried->second > 0);
        });
        if (best.empty()) {
            return;
        }
        next_shot_ = fight_clock_ + 0.3f;
        const auto def = items.find(best);
        hold(def != items.end() && def->second.type.starts_with("weapon_melee") ? 1 : 2, best, player);
    }
    // Takes `picked` in hand as its menu's pick does (1 melee, F1: wielded;
    // 2 a gun, F2: readied; 3 clothes, F3: worn).
    void hold(int kind, const std::string& picked, sim::Player& player) {
        // What the character may not wield is not taken (CBasePlayer::
        // SelectItem, vampire.dll 0x100b80b1: with the claws out, nothing else).
        if ((kind == 1 || kind == 2) && player.character() && !player.character()->can_wield(picked)) {
            return;
        }
        if (kind == 1 || kind == 2) {
            last_held_ = in_hand(); // For lastinv.
        }
        if (kind == 1 && !fighter_.current() && wield(picked)) {
            sim::play_item_sound(*simulation_, picked, "deploy", player.id());
            gun_ready_ = false;
            fists_ = true;
            camera_mode_.wield(game::CameraClass::Melee);
            if (characters_) {
                characters_->set_player_weapon(wield_model_);
            }
            std::cout << "wielding " << wielded_ << "\n";
        } else if (kind == 2 && ready_gun(picked)) {
            sim::play_item_sound(*simulation_, picked, "deploy", player.id());
            readied_gun_ = picked;
            fists_ = false;
            camera_mode_.wield(game::CameraClass::Ranged);
            if (characters_) {
                characters_->set_player_weapon(gun_model_);
            }
            std::cout << "readied " << picked << "\n";
        } else if (kind == 3 && player.character() && player.character()->wear(picked)) {
            // Worn: its effects, and the body for it (above, as the frame
            // begins).
            std::cout << "wearing " << picked << "\n";
        }
    }
    // The armour worn (the character's; docs/scripting/characters.md#armour).
    std::string worn_armor() const {
        const sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        const sim::Character* c = p ? p->character() : nullptr;
        return c ? c->armor() : std::string();
    }

public:
    // The fists and melee weapons (kind 1) or the guns (2) carried, in
    // their places in the menus (F1, F2).
    std::vector<std::string> carried_weapons(const sim::Character& c, int kind) const {
        const auto& defs = simulation_->rules()->item_defs;
        std::vector<std::string> out;
        if (kind == 1) {
            out.push_back("item_w_fists");
        }
        for (const auto& [name, count] : c.items) {
            const auto item = defs.find(name);
            if (count <= 0 || item == defs.end() || formats::iequals(name, "item_w_fists") ||
                !item->second.visible_in_hud) {
                continue;
            }
            if (kind == 1 ? sim::melee_item(item->second) : sim::ranged_item(item->second)) {
                out.push_back(name);
            }
        }
        std::stable_sort(out.begin(), out.end(), [&](const std::string& a, const std::string& b) {
            return defs.at(a).bucket_position < defs.at(b).bucket_position;
        });
        return out;
    }
    std::pair<std::vector<ui::HotkeysWindow::Weapon>, std::vector<ui::HotkeysWindow::Weapon>> hotkey_weapons() const override {
        std::pair<std::vector<ui::HotkeysWindow::Weapon>, std::vector<ui::HotkeysWindow::Weapon>> out;
        const sim::Player* player = simulation_ ? simulation_->player() : nullptr;
        if (!player || !player->character() || !simulation_->rules()) {
            return out;
        }
        const auto& defs = simulation_->rules()->item_defs;
        for (int kind = 1; kind <= 2; ++kind) {
            for (const std::string& name : carried_weapons(*player->character(), kind)) {
                const auto it = defs.find(name);
                (kind == 1 ? out.first : out.second)
                    .push_back({name, it != defs.end() && !it->second.print_name.empty() ? it->second.print_name : name});
            }
        }
        return out;
    }
    // vhotkey_int (vampire.dll 0x100d8220): a discipline is made the one
    // the right button uses, at its power; a weapon carried is taken in hand
    // (SelectItem; not again if in hand); a blood pack carried is drunk.
    // The selection bar open is closed first (vhotkey, client.dll
    // 0x100591b0). *OpenBL's:* nothing while frenzying (the Beast has the
    // controls); an unnamed discipline slot (the init's leftovers, the
    // original's discipline 0 with no power) does nothing.
    void run_hotkey(int slot) override {
        sim::Player* player = simulation_ ? simulation_->player() : nullptr;
        if (!player || !player->character() || !simulation_->rules() || slot < 0 || slot >= 10 ||
            simulation_->frenzy().frenzying()) {
            return;
        }
        sim::Character& c = *player->character();
        item_menu_.clear();
        menu_kind_ = 0;
        const sim::Character::Hotkey h = c.hotkeys[static_cast<std::size_t>(slot)];
        using T = sim::Character::HotkeyType;
        switch (h.type) {
        case T::Discipline:
            if (!h.name.empty()) {
                c.selected_discipline = h.name;
                c.selected_level = h.level; // 0: no power chosen (the shown level is then its own).
            }
            break;
        case T::Melee:
        case T::Ranged: {
            if (h.name.empty() || formats::iequals(in_hand().second, h.name)) {
                break;
            }
            const auto& defs = simulation_->rules()->item_defs;
            const auto it = defs.find(h.name);
            const auto carried = c.items.find(h.name);
            const bool have = formats::iequals(h.name, "item_w_fists") || (carried != c.items.end() && carried->second > 0);
            if (it == defs.end() || !have) {
                break;
            }
            const int kind = sim::melee_item(it->second) ? 1 : sim::ranged_item(it->second) ? 2 : 0;
            if (kind != 0) {
                hold(kind, h.name, *player);
            }
            break;
        }
        case T::Bloodpack:
        case T::BlueBloodpack:
        case T::ElderVitae: {
            const char* pack = h.type == T::Bloodpack       ? "item_g_bloodpack"
                               : h.type == T::BlueBloodpack ? "item_g_bluebloodpack"
                                                            : "item_g_eldervitaepack";
            if (const auto it = c.items.find(pack); it != c.items.end() && it->second > 0) {
                inventory_action(ui::Inventory::Request::Use, pack);
            }
            break;
        }
        case T::None:
            break;
        }
    }
    void inventory_action(ui::Inventory::Request request, const std::string& item) override {
        sim::Player* player = simulation_ ? simulation_->player() : nullptr;
        sim::Character* c = player ? player->character() : nullptr;
        if (!player || !c || !simulation_->rules()) {
            return;
        }
        const auto& defs = simulation_->rules()->item_defs;
        const auto def = defs.find(item);
        if (def == defs.end()) {
            return;
        }
        if (request == ui::Inventory::Request::Read) {
            std::string raised;
            if (sim::read_book(*c, item, &raised)) {
                simulation_->infobar("Skill_Increased");
                std::cout << "read " << item << ": " << raised << " " << c->current(raised) << "\n";
            }
            return;
        }
        if (request == ui::Inventory::Request::Use) {
            if (formats::iequals(def->second.occult_power, "regen")) {
                if (sim::drink_chalice(*simulation_, *c)) {
                    std::cout << "drank from the chalice: blood " << c->current("BloodPool") << ", "
                              << c->chalice_blood << " left in it\n";
                }
                return;
            }
            if (sim::drink_blood_pack(*simulation_, *c, item)) {
                std::cout << "drank " << item << ": blood " << c->current("BloodPool") << "\n";
            }
            return;
        }
        if (request == ui::Inventory::Request::Equip) {
            const int kind = sim::melee_item(def->second)                    ? 1
                             : sim::ranged_item(def->second) ? 2
                             : def->second.type.starts_with("armor")          ? 3
                                                                              : 0;
            if (kind == 0) {
                std::cout << item << ": nothing holds it yet\n";
            }
            hold(kind, item, *player);
            return;
        }
        // Drop: out of the hands if it is the last one there, then on the
        // floor a step ahead (OpenBL's place: the original's dropitem was not
        // traced), a gun with the rounds in its magazine.
        const auto had = c->items.find(item);
        if (had == c->items.end() || had->second <= 0 || !def->second.droppable) {
            return;
        }
        const bool last = had->second == 1;
        if (last && gun_ready_ && formats::iequals(readied_gun_, item)) {
            gun_ready_ = false;
            readied_gun_.clear();
            if (characters_) {
                characters_->set_player_weapon({});
            }
        }
        if (last && formats::iequals(wielded_, item)) {
            wield("item_w_fists");
            if (characters_) {
                characters_->set_player_weapon(fists_ ? wield_model_ : std::string());
            }
        }
        int rounds = -1;
        if (sim::keeps_rounds(def->second)) {
            const auto loaded = c->magazines.find(item);
            rounds = loaded != c->magazines.end() ? loaded->second : def->second.magazine;
        }
        const float r = player->facing() * 0.017453292f;
        const formats::Vec3 at = player->feet();
        simulation_->lay_item(item, {at[0] + 24.0f * std::cos(r), at[1] + 24.0f * std::sin(r), at[2]}, player->facing(),
                              rounds, player->id());
        if (--had->second <= 0) {
            c->items.erase(had);
            c->magazines.erase(item);
        }
        std::cout << "dropped " << item << "\n";
    }

private:
    // The player's guns (docs/scripting/melee.md#the-players-guns): readied
    // from the F2 menu, fired with the left button, reloaded with R.
    bool ready_gun(const std::string& name) {
        const auto& items = simulation_->rules()->item_defs;
        const auto item = items.find(name);
        if (item == items.end() || item->second.activations.empty()) {
            return false;
        }
        // In the fire mode it was left in (a Toggle_Primary_Mode gun's).
        const sim::Player* holder = simulation_->player();
        const sim::Character* c = holder ? holder->character() : nullptr;
        gun_mode_ = 0;
        if (const auto mode = c ? c->fire_modes.find(name) : std::map<std::string, int, sim::ILess>::const_iterator{};
            c && mode != c->fire_modes.end() && mode->second == 1) {
            gun_mode_ = 1;
        }
        gun_activation(item->second);
        // Its Secondary: Toggle_Primary_Mode switches the fire mode.
        const std::size_t secondary = item->second.activation_index("Secondary");
        gun_toggle_ = secondary != std::string_view::npos &&
                              formats::iequals(formats::vdata_field(item->second.activations[secondary], "Type"),
                                               "Toggle_Primary_Mode")
                          ? secondary
                          : std::string_view::npos;
        // Or Zoom_Out_Loop, a scoped gun's zoom, whose block's dice and
        // rounds a zoomed shot takes; it starts at the first of its
        // Scope_Ranges that is no zoom (0x1023a2a0).
        gun_zoom_block_ = secondary != std::string_view::npos &&
                                  formats::iequals(formats::vdata_field(item->second.activations[secondary], "Type"),
                                                   "Zoom_Out_Loop") &&
                                  !item->second.scope_ranges.empty()
                              ? secondary
                              : std::string_view::npos;
        gun_scopes_ = item->second.scope_ranges;
        drop_zoom();
        if (gun_zoom_block_ != std::string_view::npos) {
            const auto& z = item->second.activations[gun_zoom_block_];
            zoom_weapon_ = sim::MeleeWeapon::from_activation(z);
            std::tie(zoom_cost_, zoom_pellets_) = rounds_of(z);
        }
        gun_size_ = std::max(item->second.magazine, 1);
        magazine(name); // Given loaded, unless a save says otherwise.
        gun_model_ = player_female_ && !item->second.wield_model_f.empty() ? item->second.wield_model_f
                                                                           : item->second.wield_model_m;
        if (formats::normalize_game_path(gun_model_).ends_with("w_null.mdl")) {
            gun_model_.clear();
        }
        gun_view_model_ = item->second.view_model;
        if (formats::normalize_game_path(gun_view_model_).ends_with("w_null.mdl")) {
            gun_view_model_.clear();
        }
        gun_singly_ = item->second.reload_single;
        gun_auto_reload_ = (item->second.item_flags & 2) == 0;
        gun_auto_switch_ = (item->second.item_flags & 4) == 0;
        reloading_ = false; // (Another gun's reload is let go.)
        gun_ready_ = true;
        // The draw (docs/scripting/melee.md#the-draw): nothing fires,
        // zooms or reloads until it ends (the ranged WeaponIdle, 0x102394a4:
        // the owner's next attack at the draw's end, the gun's own attacks
        // now; CBasePlayer::ItemPostFrame, 0x10174ce0, runs only the busy
        // frame until then).
        view_activity("ACT_VM_DRAW");
        draw_until_ = fight_clock_ + view_seconds("ACT_VM_DRAW", c);
        next_shot_ = next_secondary_ = draw_until_;
        return true;
    }
    // The readied gun's attack in its fire mode (gun_mode_): the block
    // tagged Primary, or PrimaryMode2 (vampire.dll 0x102517e0).
    void gun_activation(const formats::ItemDef& item) {
        gun_attack_ = item.primary(gun_mode_);
        const auto& a = item.activations[gun_attack_];
        const auto number = [&](std::string_view key, float fallback) {
            const std::string_view v = formats::vdata_field(a, key);
            return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
        };
        gun_weapon_ = sim::MeleeWeapon::from_activation(a);
        gun_sizes_ = sim::CrosshairSizes::from_activation(a);
        gun_kick_ = sim::GunKick::from_activation(a);
        gun_knockback_ = sim::KnockbackDistances::from_activation(a);
        gun_rate_ = number("Attack_Rate", 0.5f);
        // allow_autofire: it fires while the button is held; else each
        // shot takes a press (ItemPostFrame, 0x10253ea0, drops a held
        // attack, 0x10257820 reading the flag).
        gun_autofire_ = formats::vdata_field(a, "allow_autofire") == "1";
        std::tie(gun_cost_, gun_pellets_) = rounds_of(a);
    }
    // An activation's rounds a shot takes and pellets it fires: the
    // activation's reader (0x1025935b), Ammo_Cost 0 by default, Ammo_Fired
    // as many as it costs, at least 1.
    static std::pair<int, int> rounds_of(const formats::VdataFields& a) {
        const auto number = [&](std::string_view key, float fallback) {
            const std::string_view v = formats::vdata_field(a, key);
            return v.empty() ? fallback : static_cast<float>(std::atof(std::string(v).c_str()));
        };
        const int cost = std::max(0, static_cast<int>(number("Ammo_Cost", 0.0f)));
        return {cost, std::max(1, static_cast<int>(number("Ammo_Fired", static_cast<float>(std::max(cost, 1)))))};
    }
    // The secondary's wait (0x102383b0, the zoom's and the toggle's): it
    // goes when the last secondary's has passed, and holds both attacks for
    // its block's Attack_Rate.
    bool secondary_ready(const formats::ItemDef& item, std::size_t block) {
        if (fight_clock_ < next_secondary_ || reloading_) {
            return false;
        }
        const std::string_view rate = formats::vdata_field(item.activations[block], "Attack_Rate");
        next_secondary_ = fight_clock_ + (rate.empty() ? 0.5f : static_cast<float>(std::atof(std::string(rate).c_str())));
        next_shot_ = std::max(next_shot_, next_secondary_);
        return true;
    }
    // A scoped gun's secondary (0x10239d80): the next of its Scope_Ranges,
    // round to the first; a fov of 0 is the view's own and shows the view
    // model again, any other hides it (player +0x1f14) and narrows the view
    // to it (m_iFOV, horizontal at 4:3). The original plays the block's
    // "zoom_in" going back out and "zoom_out" going in (its sound types 4
    // and 9).
    void cycle_zoom(sim::Player& player) {
        const auto& items = simulation_->rules()->item_defs;
        const auto item = items.find(readied_gun_);
        if (item == items.end() || gun_scopes_.empty() || !secondary_ready(item->second, gun_zoom_block_)) {
            return;
        }
        zoom_index_ = zoom_index_ + 1 >= static_cast<int>(gun_scopes_.size()) ? 0 : zoom_index_ + 1;
        const int fov = gun_scopes_[static_cast<std::size_t>(zoom_index_)];
        sim::play_item_sound(*simulation_, readied_gun_, fov == 0 ? "zoom_in" : "zoom_out", player.id(),
                             gun_zoom_block_);
        std::cout << (fov == 0 ? std::string("zoom off") : "zoom " + std::to_string(fov)) << "\n";
    }
    // The fov the scope narrows the view to (horizontal degrees), 0 none.
    // The scope back at its first unzoomed range (0x1023a2a0; else the first).
    void drop_zoom() {
        zoom_index_ = 0;
        for (std::size_t i = 0; i < gun_scopes_.size(); ++i) {
            if (gun_scopes_[i] == 0) {
                zoom_index_ = static_cast<int>(i);
                break;
            }
        }
    }
    int zoom_fov() const {
        return gun_ready_ && gun_zoom_block_ != std::string_view::npos && zoom_index_ >= 0 &&
                       zoom_index_ < static_cast<int>(gun_scopes_.size())
                   ? gun_scopes_[static_cast<std::size_t>(zoom_index_)]
                   : 0;
    }
    // A Toggle_Primary_Mode gun's secondary (0x10239270): mode 1 to 2
    // plays ACT_VM_TOPRIMARY2 and its "to_mode2", 2 to 1 ACT_VM_TOPRIMARY1
    // and "to_mode1"; then the infobar's Weapon_Mode_Select (26) with the
    // new mode's number (0 or 1, as the server sends it; the client prints
    // "%s%d").
    void toggle_fire_mode(sim::Player& player) {
        const auto& items = simulation_->rules()->item_defs;
        const auto item = items.find(readied_gun_);
        if (item == items.end() || gun_toggle_ == std::string_view::npos || !secondary_ready(item->second, gun_toggle_)) {
            return;
        }
        gun_mode_ = gun_mode_ == 1 ? 0 : 1;
        if (sim::Character* c = player.character()) {
            c->fire_modes[readied_gun_] = gun_mode_;
        }
        gun_activation(item->second);
        view_activity(gun_mode_ == 1 ? "ACT_VM_TOPRIMARY2" : "ACT_VM_TOPRIMARY1");
        sim::play_item_sound(*simulation_, readied_gun_, gun_mode_ == 1 ? "to_mode2" : "to_mode1", player.id(),
                             gun_toggle_);
        simulation_->infobar("Weapon_Mode_Select", 26, std::to_string(gun_mode_));
        std::cout << "fire mode " << (gun_mode_ + 1) << "\n";
    }
    // The hands under a view model: the Nosferatu's for the Nosferatu, else
    // the shared ones, by sex. The files are named unevenly (the shared
    // female's "female_hands", as client.dll names it at 0x102c6674; the
    // Nosferatu female's "fem_hands").
    std::string view_hands(const sim::Character* c) const {
        const bool nosferatu = c && sim::clan_name(c->current("Clan")) == "Nosferatu";
        if (nosferatu) {
            return player_female_ ? "models/hands/female/nosferatu/v_nosferatu_fem_hands.mdl"
                                  : "models/hands/male/nosferatu/v_nosferatu_male_hands.mdl";
        }
        return player_female_ ? "models/hands/female/shared/v_shared_female_hands.mdl"
                              : "models/hands/male/shared/v_shared_male_hands.mdl";
    }
    void view_activity(const char* activity) {
        vm_activity_ = gun_act(activity);
        ++vm_restart_;
        vm_started_ = fight_clock_; // Unseen in third person, it plays on all the same.
    }
    // The hands' activity for a view model's (render::ViewModel::hands_activity):
    // the first the readied gun's table gives that the hands have.
    // (ActivityOverride, vampire.dll 0x1024f210, takes the first the body's
    // model or the hands' has; the body's has no ACT_VM_ ones.)
    const std::string& hands_activity(const std::string& hands, const std::string& activity) {
        if (hands_activities_model_ != hands || hands_translated_gun_ != readied_gun_) {
            if (hands_activities_model_ != hands) {
                hands_activities_ = game::model_activities(gfs_, hands);
                hands_activities_model_ = hands;
            }
            hands_translated_.clear();
            hands_translated_gun_ = readied_gun_;
        }
        auto it = hands_translated_.find(activity);
        if (it == hands_translated_.end()) {
            it = hands_translated_
                     .emplace(activity, game::first_present(game::player_view_activities(readied_gun_, activity),
                                                            hands_activities_))
                     .first;
        }
        return it->second;
    }
    // A layer over whatever the body stands or moves in (SetNormalAnimation's
    // layer, vampire.dll 0x101646e9): `activity` through the gun's table, on
    // the player's one overlay layer (0x1015fbb0), so it takes the place of
    // the one before, at the player's time scale (the layer's rate,
    // 0x1015fc1c). Unless asked to `restart`, the same layer still playing
    // is not begun again.
    // - The reload's (SetAnimation's PLAYER_RELOAD, 0x10164e62, from the
    //   reload's start, 0x10254d08, not restarting): ACT_RELOAD_LAYER_GLOCK.
    //   The Ithaca's shells share one until it ends. It readies nothing.
    // - The shot's (PLAYER_ATTACK1 with a gun, 0x10164dfc, from each shot,
    //   CWeaponRanged 0x10238661, restarting): ACT_RANGE_ATTACK_LAYER_GLOCK.
    void body_layer(const sim::Character* c, std::string_view activity, bool restart) {
        const std::string& model = moves_model();
        if (model.empty()) {
            return;
        }
        if (body_activities_model_ != model) {
            body_activities_ = game::model_activities(gfs_, model);
            body_activities_model_ = model;
        }
        const std::string name =
            game::first_present(game::player_weapon_activities(readied_gun_, activity), body_activities_);
        if (name.empty() || (!restart && body_layer_ && formats::iequals(body_layer_->name, name) &&
                             fight_clock_ < body_layer_->start + body_layer_->seconds)) {
            return;
        }
        if (const float seconds = game::sequence_seconds(gfs_, model, name); seconds > 0.0f) {
            body_layer_ = BodyLayer{name, fight_clock_, seconds / (c ? sim::celerity_rate(*c) : 1.0f)};
        }
    }
    // In fire mode 2 the gun's view model plays its second set: the idles,
    // the fidget and the dry fire chosen by the mode (vampire.dll
    // 0x10239416, 0x102393e0, 0x10238247), the rest by the same names
    // (the Uzi's model has FIRE2, DRAW2, RELOAD2 and no TOPRIMARY).
    std::string gun_act(std::string_view activity) const {
        static constexpr std::pair<std::string_view, std::string_view> kSecond[] = {
            {"ACT_VM_IDLE", "ACT_VM_IDLE2"},
            {"ACT_VM_IDLE_EMPTY", "ACT_VM_IDLE2_EMPTY"},
            {"ACT_VM_FIDGET", "ACT_VM_FIDGET2"},
            {"ACT_VM_DRAW", "ACT_VM_DRAW2"},
            {"ACT_VM_LOWER", "ACT_VM_LOWER2"},
            {"ACT_VM_PRIMARYATTACK", "ACT_VM_FIRE2"},
            {"ACT_VM_EMPTIED", "ACT_VM_EMPTIED2"},
            {"ACT_VM_RELOAD", "ACT_VM_RELOAD2"},
            {"ACT_VM_RELOAD_BEGIN", "ACT_VM_RELOAD2_BEGIN"},
            {"ACT_VM_RELOAD_COMPLETE", "ACT_VM_RELOAD2_COMPLETE"},
            {"ACT_VM_DRYFIRE", "ACT_VM_DRYFIRE2"},
        };
        if (gun_mode_ == 1) {
            for (const auto& [first, second] : kSecond) {
                if (activity == first) {
                    return std::string(second);
                }
            }
        }
        return std::string(activity);
    }
    // How long the view model plays `activity` (its first sequence of it,
    // as drawn), on the world's clock: over the Celerity rate, as the
    // original divides by the player's time scale (0x10254de3); 1 s without
    // one.
    float view_seconds(const char* activity, const sim::Character* c) {
        float seconds = 1.0f;
        if (const formats::MdlFile* mdl = gun_view_model_.empty() ? nullptr : hitbox_model(gun_view_model_)) {
            for (const formats::MdlSequence& seq : mdl->sequences) {
                if (formats::iequals(seq.activity_name, gun_act(activity))) {
                    seconds = anim::sequence_duration(*mdl, seq);
                    break;
                }
            }
        }
        return seconds / (c ? sim::celerity_rate(*c) : 1.0f);
    }
    // DefaultReload (0x10254b00), through Reload (0x10239570): with room in
    // the magazine and rounds carried, the view model's reload
    // (ACT_VM_RELOAD; a round-at-a-time gun's first, ACT_VM_RELOAD_BEGIN)
    // and its sound; no shot until it ends.
    bool start_reload(sim::Player& player) {
        const sim::Character* c = player.character();
        if (!c) {
            return false;
        }
        const auto carried = c->ammo.find(readied_gun_);
        const int room = gun_size_ - magazine(readied_gun_);
        if (room <= 0 || carried == c->ammo.end() || carried->second <= 0) {
            return false;
        }
        reload_began_ = gun_singly_ && !reloading_;
        if (!reloading_) {
            reload_stop_ = false;
        }
        const char* activity = reload_began_ ? "ACT_VM_RELOAD_BEGIN" : "ACT_VM_RELOAD";
        view_activity(activity);
        body_layer(c, "ACT_RELOAD_LAYER", false); // And the body's, in step: seen whichever way the camera is.
        sim::play_item_sound(*simulation_, readied_gun_, "reload", player.id());
        next_shot_ = std::max(next_shot_, fight_clock_ + view_seconds(activity, c));
        reload_until_ = next_shot_;
        reloading_ = true;
        return true;
    }
    // CheckReload (0x10255050), when the reload's animation is over. A
    // magazine is filled with what it has room for of the rounds carried
    // (FinishReload, 0x102552c0), and may fire at once. A round at a time,
    // one is put in (not for ACT_VM_RELOAD_BEGIN) and the next started, until
    // it is full, the rounds run out or fire was pressed with rounds in;
    // then ACT_VM_RELOAD_COMPLETE plays, and the gun fires after it.
    void check_reload(sim::Player& player) {
        sim::Character* c = player.character();
        if (!reloading_ || fight_clock_ < reload_until_ || !c) {
            return;
        }
        int& rounds = magazine(readied_gun_);
        int& carried = c->ammo[readied_gun_];
        if (!gun_singly_) {
            const int taken = std::max(std::min(gun_size_ - rounds, carried), 0);
            rounds += taken;
            carried -= taken;
            reloading_ = false;
            std::cout << "reloaded: " << rounds << "/" << carried << "\n";
            return;
        }
        if (!reload_stop_ && carried > 0 && rounds < gun_size_) {
            if (!reload_began_) {
                ++rounds;
                --carried;
            }
            if (start_reload(player)) {
                return;
            }
        }
        reloading_ = false;
        view_activity("ACT_VM_RELOAD_COMPLETE");
        next_shot_ = std::max(next_shot_, fight_clock_ + view_seconds("ACT_VM_RELOAD_COMPLETE", c));
        std::cout << "reloaded: " << rounds << "/" << carried << "\n";
    }
    // A model's hitboxes, read once a model.
    const formats::MdlFile* hitbox_model(const std::string& model) {
        const std::string path = formats::normalize_game_path(model);
        auto it = hitbox_models_.find(path);
        if (it == hitbox_models_.end()) {
            it = hitbox_models_.emplace(path, gfs_.model(path)).first;
        }
        return it->second.get();
    }
    // Where a line from `start` to `end` leaves the box of an NPC standing
    // at `at` (its fraction along the line; 1 if it does not).
    static float leaves_npc_box(const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& at) {
        float enter = 0.0f, leave = 1.0f;
        for (int k = 0; k < 3; ++k) {
            const float d = end[k] - start[k];
            const float lo = at[k] + sim::kNpcHullMins[k], hi = at[k] + sim::kNpcHullMaxs[k];
            if (std::abs(d) < 1e-9f) {
                if (start[k] < lo || start[k] > hi) {
                    return 1.0f;
                }
                continue;
            }
            float t0 = (lo - start[k]) / d, t1 = (hi - start[k]) / d;
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            enter = std::max(enter, t0);
            leave = std::min(leave, t1);
        }
        return enter <= leave ? leave : 1.0f;
    }
    // A shot through a ragdoll (a dead NPC's, a map's) pushes it: client.dll's
    // CRagdollBulletEnumerator (0x100390a0) stops at the first ragdoll the
    // shot's line meets (its hitboxes as it lies, here) and gives its root
    // body an impulse of 4000 along the line where it meets it (0x1003904b).
    // The shot goes on (the ragdolls are the client's).
    void push_ragdoll(const sim::Player& player, const formats::Vec3& from, const formats::Vec3& to) {
        float best = 2.0f;
        game::Ragdoll* struck = nullptr;
        for (auto& [id, ragdoll] : ragdolls_) {
            const sim::Entity* e = id == player.id() ? nullptr : simulation_->entity(id);
            const formats::MdlFile* mdl = e && !e->hidden() ? hitbox_model(std::string(e->value("model"))) : nullptr;
            if (!mdl) {
                continue;
            }
            if (const auto hit = game::trace_hitboxes(*mdl, ragdoll.pose(), from, to); hit && hit->fraction < best) {
                best = hit->fraction;
                struck = &ragdoll;
            }
        }
        if (!struck) {
            return;
        }
        formats::Vec3 dir{to[0] - from[0], to[1] - from[1], to[2] - from[2]};
        const float len = std::max(std::hypot(dir[0], dir[1], dir[2]), 1e-3f);
        const formats::Vec3 at{from[0] + dir[0] * best, from[1] + dir[1] * best, from[2] + dir[2] * best};
        struck->push(at, {dir[0] / len * 4000.0f, dir[1] / len * 4000.0f, dir[2] / len * 4000.0f});
        std::cout << "(a ragdoll pushed) ";
    }
    // Which way a gun's shot leaves the eyes: along the view and its punch
    // (0x10176520). *OpenBL's* (Aim at the Crosshair in Third Person,
    // docs/CAMERA.md#aiming-in-third-person): in third person, toward what
    // the crosshair covers. The original fires along the eyes' own line,
    // which from the camera behind and above them passes over the crosshair
    // beyond some 80 units (30 units over it at 300, over 120 at 1000).
    // The crosshair's line (the view last drawn, turned by the punch) is
    // traced as a shot from where it passes the eyes, so nothing between
    // the camera and the player is aimed at.
    formats::Vec3 gun_aim(const sim::Player& player, const viewer::Camera& camera) const {
        const float y = glm::radians(camera.yaw + camera.punch_yaw);
        const float p = glm::radians(camera.pitch + camera.punch_pitch);
        const formats::Vec3 along{std::cos(p) * std::cos(y), std::cos(p) * std::sin(y), std::sin(p)};
        if ((options_ && !options_->third_person_crosshair_aim) || !camera_mode_.third_person() || !player_view_ ||
            third_person_.transition() < 1.0f || feed_blend_ > 0.0f || simulation_->camera_override()) {
            return along;
        }
        const float vy = glm::radians(player_view_->yaw + camera.punch_yaw);
        const float vp = glm::radians(player_view_->pitch + camera.punch_pitch);
        const formats::Vec3 f{std::cos(vp) * std::cos(vy), std::cos(vp) * std::sin(vy), std::sin(vp)};
        const formats::Vec3 eye = player.eye();
        const formats::Vec3& c = player_view_->position;
        const float in = std::max((eye[0] - c[0]) * f[0] + (eye[1] - c[1]) * f[1] + (eye[2] - c[2]) * f[2], 0.0f);
        const formats::Vec3 from{c[0] + f[0] * in, c[1] + f[1] * in, c[2] + f[2] * in};
        constexpr float kReach = 8192.0f;
        const sim::Trace t = simulation_->trace(
            from, {from[0] + f[0] * kReach, from[1] + f[1] * kReach, from[2] + f[2] * kReach}, {0, 0, 0}, {0, 0, 0},
            sim::contents::Shot, player.id());
        const formats::Vec3 d{t.end[0] - eye[0], t.end[1] - eye[1], t.end[2] - eye[2]};
        const float len = std::hypot(d[0], d[1], d[2]);
        if (len < 1.0f || d[0] * f[0] + d[1] * f[1] + d[2] * f[2] < 0.5f * len) {
            return along; // Up against something, or turned more than 60 degrees from the crosshair's line.
        }
        return {d[0] / len, d[1] / len, d[2] / len};
    }

    // A shot along `aim` from the eyes: its pellets scattered by the ranged
    // accuracy; each thing they meet is struck once, by the share of them
    // that met it (docs/scripting/melee.md#a-shots-damage).
    void fire(sim::Player& player, formats::Vec3 aim, bool pressed) {
        if (fight_clock_ < next_shot_) {
            return;
        }
        // The next shot's wait on the world's clock: the gun's over the
        // Celerity rate (CWeaponRanged::Attack, 0x102386d7), so it fires as
        // often as ever as the player sees it, the world slowed. A press
        // counts it from now (ItemPostFrame, 0x10254024); held, from the
        // last shot's due time, so autofire keeps its beat (at most one
        // shot a frame: *OpenBL's*).
        const sim::Character* shooter = player.character();
        const float wait = gun_rate_ / (shooter ? sim::celerity_rate(*shooter) : 1.0f);
        next_shot_ = (pressed ? fight_clock_ : std::max(next_shot_, fight_clock_ - wait)) + wait;
        simulation_->note_combat();
        int& rounds = magazine(readied_gun_);
        // Under water too (docs/scripting/melee.md#under-water).
        if (rounds <= 0) {
            // Empty (CWeaponRanged's HandleFireOnEmpty, 0x10238230): the
            // empty sound and the dry fire, the next try after it.
            sim::play_item_sound(*simulation_, readied_gun_, "empty", player.id(), gun_attack_);
            std::cout << "click: empty (R reloads)\n";
            view_activity("ACT_VM_DRYFIRE");
            next_shot_ = fight_clock_ + view_seconds("ACT_VM_DRYFIRE", shooter);
            return;
        }
        // Zoomed (the scope past its first range), the shot is the zoom
        // block's: its dice, rounds and pellets (the bullet function takes
        // the Secondary activation, 0x102387d4), and it goes straight along
        // the aim (FireBullets adds no spread while m_iFOV is set,
        // 0x102689f7). The rate, the kick and the bloom stay the attack's.
        const bool zoomed = gun_zoom_block_ != std::string_view::npos && zoom_index_ > 0;
        const sim::MeleeWeapon& shot_weapon = zoomed ? zoom_weapon_ : gun_weapon_;
        const int shot_cost = zoomed ? zoom_cost_ : gun_cost_, shot_pellets = zoomed ? zoom_pellets_ : gun_pellets_;
        // Its Ammo_Cost, at most what is in (the bullet function, 0x102387b0;
        // every gun's is 1).
        rounds -= std::min(shot_cost, rounds);
        sim::play_item_sound(*simulation_, readied_gun_, "attack", player.id(), gun_attack_);
        muzzle_shots_.push_back({view_model_ ? render::CharacterRenderer::kViewModel : render::CharacterRenderer::kPlayerBody,
                                 player.id(), readied_gun_});
        // Heard far off, through walls (docs/scripting/perception.md); and
        // Obfuscate's cover broken at every level (the weapon's fire sets
        // the owner's misc flag 0x200000, vampire.dll 0x10238819).
        simulation_->make_noise(sim::NoiseType::PlayerGunshotBase, player.eye(), player.id());
        simulation_->perception().note_player_action(sim::kObfuscateAttacking |
                                                     sim::kObfuscateAttackingNotStealth);
        view_activity(rounds > 0 ? "ACT_VM_PRIMARYATTACK" : "ACT_VM_EMPTIED");
        // Then the owner's SetAnimation(PLAYER_ATTACK1) (0x10238661): the
        // gun readied for 5 s (0x1016498a stamps the time, 0x1015fdf0) and
        // the shot laid over the body from now. Only a shot: the dry fire
        // above (HandleFireOnEmpty, 0x10238230) calls neither, so an empty
        // gun's click readies nothing.
        last_attack_ = fight_clock_;
        body_layer(shooter, "ACT_RANGE_ATTACK1_LAYER", true);
        // Each of its Ammo_Fired pellets (FireBullets, 0x10268900; 8 for the
        // shotguns) scattered on its own by the player's ranged accuracy
        // (0x10268170 takes the player's for the shot, not the gun's
        // SpreadAngle, an NPC's), as it was before the shot; the shot then
        // blooms it (0x10160560).
        formats::Vec3 side{-aim[1], aim[0], 0};
        const float sl = std::max(std::hypot(side[0], side[1]), 1e-3f);
        side = {side[0] / sl, side[1] / sl, 0};
        const formats::Vec3 up{aim[1] * side[2] - aim[2] * side[1], aim[2] * side[0] - aim[0] * side[2],
                               aim[0] * side[1] - aim[1] * side[0]};
        const float spread = zoomed ? 0.0f : accuracy_.spread();
        const float skill = shooter ? static_cast<float>(shooter->trait(gun_weapon_.feat).value_or(0)) : 0.0f;
        accuracy_.fired(gun_sizes_, skill);
        // The kick (0x102397b0, after the shot, 0x10255ad5): the view
        // punched up and aside, less the better the weapon feat.
        const auto [kick_pitch, kick_yaw] = gun_kick_.roll(skill, melee_rng_);
        punch_.kick(kick_pitch, kick_yaw);
        const formats::Vec3 eye = player.eye();
        // A gun that fires projectiles (the crossbows: fires_projectile, a
        // projectile_model) launches each pellet as one from the shot's
        // source, the eyes, at its projectile_velocity over the player's
        // Celerity divisor (FireBullets, 0x10268b4a: 1 below level 3); it
        // strikes what it touches when it gets there (player_bolts_).
        const formats::ItemDef* gun_def = nullptr;
        if (simulation_->rules()) {
            const auto& defs = simulation_->rules()->item_defs;
            if (const auto d = defs.find(readied_gun_); d != defs.end()) {
                gun_def = &d->second;
            }
        }
        const bool projectile = gun_def && gun_def->fires_projectile && !gun_def->projectile_model.empty();
        std::vector<ShotPellet> pellets;
        for (int n = 0; n < shot_pellets; ++n) {
            formats::Vec3 dir = sim::spread_direction(aim, side, up, spread, melee_rng_);
            const float pl = std::max(std::hypot(dir[0], dir[1], dir[2]), 1e-6f);
            dir = {dir[0] / pl, dir[1] / pl, dir[2] / pl};
            if (projectile) {
                static constexpr float kSlowBullets[6] = {1, 1, 1, 1.1f, 1.3f, 1.5f};
                const int level = shooter ? std::clamp(shooter->current("Active_Celerity"), 0, 5) : 0;
                PlayerBolt b;
                b.number = ++player_bolt_number_;
                b.position = eye;
                b.direction = dir;
                b.speed = gun_def->projectile_velocity / kSlowBullets[level];
                b.share = 1.0f / static_cast<float>(shot_pellets);
                b.weapon = shot_weapon;
                b.gun = readied_gun_;
                b.knockback = gun_knockback_;
                b.skill = skill;
                b.model = gun_def->projectile_model;
                b.particles = gun_def->projectile_particles;
                player_bolts_.push_back(std::move(b));
                continue;
            }
            // As far as the original's shots reach (the bullet function's
            // distance, 56755.84 units).
            pellets.push_back(trace_pellet(player, eye, dir, kShotReach));
        }
        std::cout << "shot (" << rounds << " left)";
        if (projectile) {
            std::cout << ": " << shot_pellets << (shot_pellets > 1 ? " bolts fly\n" : " bolt flies\n");
            return;
        }
        resolve_shot(player, pellets, static_cast<float>(pellets.size()), shot_weapon, readied_gun_, gun_knockback_,
                     skill, true);
    }
    // As far as the original's shots reach (the bullet function's distance).
    static constexpr float kShotReach = 56755.84f;
    // A pellet's way from `from` along `dir` (a unit vector), `reach` units
    // at most, and what it meets.
    struct ShotPellet {
        formats::Vec3 from{}, dir{}, end{};
        sim::Trace t;
        sim::EntityId id = sim::kNoEntity;
        const sim::Entity* e = nullptr;
        sim::Character* victim = nullptr;
        std::int32_t group = 0;          // The hit group it meets.
        std::int32_t bone = -1;          // The hitbox's bone.
        std::optional<formats::Vec3> at; // Where.
        // Whether it met anything on its way: the world, a prop, a hitbox.
        bool met() const { return at.has_value() || t.fraction < 1.0f; }
    };
    ShotPellet trace_pellet(const sim::Player& player, const formats::Vec3& start, const formats::Vec3& dir,
                            float reach) {
        ShotPellet p;
        p.from = start;
        p.dir = dir;
        p.end = {start[0] + dir[0] * reach, start[1] + dir[1] * reach, start[2] + dir[2] * reach};
        // An NPC's box is met first, then its hitboxes, posed as it is
        // drawn (the original traces them, MASK_SHOT): through the box
        // between its limbs, the pellet goes on past it.
        formats::Vec3 from = start;
        for (int pass = 0; pass < 4; ++pass) {
            p.t = simulation_->trace(from, p.end, {0, 0, 0}, {0, 0, 0},
                                     sim::contents::Solid | sim::contents::Moveable | sim::contents::Window |
                                         sim::contents::Monster | sim::contents::Debris,
                                     player.id());
            p.id = static_cast<sim::EntityId>(p.t.entity);
            p.e = p.t.entity >= 0 ? simulation_->entity(p.id) : nullptr;
            p.victim = p.e && sim::npc_character_class(p.e->classname()) ? simulation_->character(p.id) : nullptr;
            if (!p.victim || sim::dead(*p.victim)) {
                break;
            }
            const auto bones = characters_ ? characters_->bone_pose(static_cast<std::int32_t>(p.id)) : std::nullopt;
            const formats::MdlFile* mdl = hitbox_model(std::string(p.e->value("model")));
            if (!bones || !mdl || mdl->hitbox_sets.empty()) {
                break; // (Not posed yet: its box.)
            }
            // Ming Xiao's (her TestHitboxes): her body's set, then her
            // tentacles' still on; before her change, her box.
            const auto* ming = dynamic_cast<const sim::Npc*>(p.e);
            const sim::MingXiaoState* tentacles = ming ? ming->ming_xiao() : nullptr;
            if (tentacles && (!ming->ming_transformed() || mdl->hitbox_sets.size() < 7)) {
                break;
            }
            if (const auto hit = tentacles ? game::trace_ming_xiao_hitboxes(*mdl, *bones, from, p.end,
                                                                             tentacles->severed_mask)
                                           : game::trace_hitboxes(*mdl, *bones, from, p.end)) {
                p.group = hit->group;
                p.bone = hit->bone;
                p.at = formats::Vec3{from[0] + (p.end[0] - from[0]) * hit->fraction,
                                     from[1] + (p.end[1] - from[1]) * hit->fraction,
                                     from[2] + (p.end[2] - from[2]) * hit->fraction};
                break;
            }
            const float out = leaves_npc_box(from, p.end, p.e->position());
            for (int k = 0; k < 3; ++k) {
                from[k] = from[k] + (p.end[k] - from[k]) * out + p.dir[k] * 0.5f;
            }
            p.victim = nullptr;
            p.e = nullptr;
            p.t = {};
        }
        return p;
    }
    // The player's projectiles in flight (CVampireProjectile: the crossbows'
    // bolts), straight along their aim; each strikes what it first touches
    // as a shot's pellet would (its touch, 0x101eec30, calls RangedDamage,
    // 0x10268330, with its share of the volley), and is gone (neither
    // crossbow's bolt sticks: projectile_sticks 0).
    struct PlayerBolt {
        std::uint32_t number = 0; // From 0x80000000 on, apart from NPCs' bullets.
        formats::Vec3 position{}, direction{};
        float speed = 0, share = 1.0f;
        float left = kShotReach; // How much further it flies.
        sim::MeleeWeapon weapon; // The shot's dice, as fired.
        std::string gun;
        sim::KnockbackDistances knockback;
        float skill = 0;
        std::string model, particles;
    };
    std::vector<PlayerBolt> player_bolts_;
    std::uint32_t player_bolt_number_ = 0x80000000u;
    void update_player_bolts(sim::Player& player, float dt) {
        for (auto it = player_bolts_.begin(); it != player_bolts_.end();) {
            PlayerBolt& b = *it;
            const float step = std::min(b.speed * dt, b.left);
            if (step <= 0.0f && b.left > 0.0f) {
                ++it;
                continue;
            }
            // Along all of its way left, so an NPC's box entered this step
            // and its hitboxes beyond are weighed as one; it strikes what
            // it meets within this step.
            ShotPellet p = trace_pellet(player, b.position, b.direction, b.left);
            const formats::Vec3 met = p.at ? *p.at : p.t.end;
            const bool here = p.met() && std::hypot(met[0] - b.position[0], met[1] - b.position[1],
                                                    met[2] - b.position[2]) <= step;
            b.left -= step;
            if (here) {
                std::cout << "bolt ";
                resolve_shot(player, {p}, 1.0f / b.share, b.weapon, b.gun, b.knockback, b.skill, false);
                // Stuck where it met the world, a prop or an NPC's hitbox.
                if (p.victim && p.bone >= 0) {
                    stick_bolt(b.number, b.model, b.particles, met, b.direction, p.id, p.bone, b.gun);
                } else if (!p.victim) {
                    stick_bolt(b.number, b.model, b.particles, met, b.direction,
                               p.t.entity > 0 && p.e ? p.id : sim::kNoEntity, -1, b.gun);
                }
                it = player_bolts_.erase(it);
                continue;
            }
            if (b.left <= 0.0f) {
                it = player_bolts_.erase(it);
                continue;
            }
            for (int k = 0; k < 3; ++k) {
                b.position[k] += b.direction[k] * step;
            }
            ++it;
        }
    }
    // Projectiles left where they hit (docs/scripting/melee.md#stuck-projectiles).
    // The original's sticking (CVampireProjectile's touch, 0x101eec30, for an
    // item with projectile_sticks): in the world it stays 15 s, in an entity
    // 75 s, and for its last 5 s it falls (MOVETYPE_FLYGRAVITY, 0x101ee850);
    // its trail gives off until it is gone. *OpenBL's:* every projectile
    // weapon's bolt sticks (the crossbows' items say 0), and one in a
    // character stays on its body when it dies (the original removes it then,
    // IsAlive, 0x101ee935).
    static constexpr float kStuckInWorld = 15.0f, kStuckInEntity = 75.0f, kStuckFalls = 5.0f;
    static constexpr float kBurningBoltRadius = 128.0f; // A burning bolt's light (OpenBL's).
    static constexpr float kStuckOut = 7.0f; // How far back of the hit its origin stays (3 of bolt.mdl's 10 in).
    struct StuckBolt {
        std::uint32_t number = 0; // Its flight's (its trail's).
        std::string model, particles;
        sim::EntityId host = sim::kNoEntity; // The prop or NPC it is in; kNoEntity: the world.
        std::int32_t bone = -1;              // An NPC's bone it is in.
        formats::Vec3 local{}, local_dir{};  // Where, in the host's frame (the bone's, the prop's from its map pose).
        formats::Vec3 position{}, direction{};
        float until = 0;                     // fight_clock_ it goes.
        // How far back of the hit its origin stays, and how far ahead of its
        // origin its tip is (bolt.mdl's 7 and 10; star_proj.mdl's 3 and 5,
        // its origin its middle).
        float out = kStuckOut, tip = 10.0f;
        // The player's thrown weapon it is (a throwing star), picked up again
        // where it lies (*OpenBL's*: docs/scripting/melee.md#throwing-stars);
        // empty for a bolt.
        std::string thrown;
        bool falling = false, landed = false;
        float fall_speed = 0;
    };
    std::vector<StuckBolt> stuck_bolts_;
    // A host's frame now: an NPC's bone (as drawn), a prop's motion from its
    // map pose; nothing if it is gone.
    std::optional<sim::Transform> host_frame(sim::EntityId host, std::int32_t bone) const {
        const sim::Entity* e = simulation_->entity(host);
        if (!e || e->removed() || e->hidden()) {
            return std::nullopt;
        }
        if (bone >= 0) {
            const auto bones = characters_ ? characters_->bone_pose(static_cast<std::int32_t>(host)) : std::nullopt;
            if (!bones || static_cast<std::size_t>(bone) >= bones->size()) {
                return std::nullopt;
            }
            const formats::MdlMatrix& m = (*bones)[static_cast<std::size_t>(bone)];
            sim::Transform t;
            t.rotation = {m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2], m[2][0], m[2][1], m[2][2]};
            t.translation = {m[0][3], m[1][3], m[2][3]};
            return t;
        }
        return simulation_->drawn_transform(host).value_or(sim::Transform{});
    }
    static formats::Vec3 frame_in(const sim::Transform& t, const formats::Vec3& p, bool point) {
        const formats::Vec3 d = point ? formats::Vec3{p[0] - t.translation[0], p[1] - t.translation[1],
                                                       p[2] - t.translation[2]}
                                      : p;
        const auto& r = t.rotation; // (Its inverse: the transpose.)
        return {r[0] * d[0] + r[3] * d[1] + r[6] * d[2], r[1] * d[0] + r[4] * d[1] + r[7] * d[2],
                r[2] * d[0] + r[5] * d[1] + r[8] * d[2]};
    }
    static formats::Vec3 frame_out(const sim::Transform& t, const formats::Vec3& p, bool point) {
        const auto& r = t.rotation;
        formats::Vec3 o{r[0] * p[0] + r[1] * p[1] + r[2] * p[2], r[3] * p[0] + r[4] * p[1] + r[5] * p[2],
                        r[6] * p[0] + r[7] * p[1] + r[8] * p[2]};
        if (point) {
            for (int k = 0; k < 3; ++k) {
                o[k] += t.translation[k];
            }
        }
        return o;
    }
    void stick_bolt(std::uint32_t number, const std::string& model, const std::string& particles,
                    const formats::Vec3& at, const formats::Vec3& dir, sim::EntityId host, std::int32_t bone,
                    const std::string& gun = {}) {
        StuckBolt s;
        s.number = number;
        s.model = model;
        s.particles = particles;
        if (const auto& rules = simulation_->rules(); rules && !gun.empty()) {
            if (const auto def = rules->item_defs.find(gun);
                def != rules->item_defs.end() && def->second.type.starts_with("weapon_thrown")) {
                s.thrown = gun;
                s.out = 3.0f;
                s.tip = 5.0f;
            }
        }
        // Its tip in what it struck: the model's origin is its tail
        // (bolt.mdl runs 10 units forward of it), so it is set back by
        // kStuckOut along its flight (*OpenBL's*: the original's projectile
        // stops with its origin, its tail, at the surface).
        s.position = {at[0] - dir[0] * s.out, at[1] - dir[1] * s.out, at[2] - dir[2] * s.out};
        s.direction = dir;
        s.until = fight_clock_ + (host == sim::kNoEntity ? kStuckInWorld : kStuckInEntity);
        if (host != sim::kNoEntity) {
            const auto frame = host_frame(host, bone);
            if (!frame) {
                return; // (Gone with what it struck: a bottle broken.)
            }
            s.host = host;
            s.bone = bone;
            s.local = frame_in(*frame, s.position, true);
            s.local_dir = frame_in(*frame, dir, false);
        }
        stuck_bolts_.push_back(std::move(s));
    }
    void update_stuck_bolts(float dt) {
        for (auto it = stuck_bolts_.begin(); it != stuck_bolts_.end();) {
            StuckBolt& s = *it;
            if (fight_clock_ >= s.until) {
                it = stuck_bolts_.erase(it);
                continue;
            }
            if (!s.falling && s.host != sim::kNoEntity) {
                const auto frame = host_frame(s.host, s.bone);
                if (!frame) {
                    it = stuck_bolts_.erase(it); // Its host gone (a prop broken, a body removed).
                    continue;
                }
                s.position = frame_out(*frame, s.local, true);
                s.direction = frame_out(*frame, s.local_dir, false);
            }
            // Its last seconds: it drops (sv_gravity's 800), to the floor.
            if (!s.falling && fight_clock_ >= s.until - kStuckFalls) {
                s.falling = true;
                // (Drawn clear of what it was in, its tip out: OpenBL's.)
                const float out = s.tip - s.out;
                for (int k = 0; k < 3; ++k) {
                    s.position[k] -= s.direction[k] * out;
                }
            }
            if (s.falling && !s.landed) {
                s.fall_speed += 800.0f * dt;
                const formats::Vec3 to{s.position[0], s.position[1], s.position[2] - s.fall_speed * dt};
                const sim::Trace t = simulation_->trace(s.position, to, {0, 0, 0}, {0, 0, 0},
                                                        sim::contents::Solid | sim::contents::Moveable, sim::kNoEntity);
                s.position = t.start_solid ? s.position : t.end;
                s.landed = t.fraction < 1.0f || t.start_solid;
            }
            if (!s.thrown.empty() && pick_up_thrown(s)) {
                it = stuck_bolts_.erase(it);
                continue;
            }
            ++it;
        }
    }
    // A throwing star the player reaches, back in the hand (*OpenBL's*,
    // docs/scripting/melee.md#throwing-stars): within 24 units of the
    // player's hull's axis, feet to eyes, while the player carries the
    // weapon, into its magazine or, the magazine full, the stars carried
    // (skill1.cfg's sk_max_throwing_star, 10). One in a living
    // character stays there.
    bool pick_up_thrown(const StuckBolt& s) {
        sim::Player* p = simulation_->player();
        sim::Character* c = p ? p->character() : nullptr;
        if (!c || sim::dead(*c) || !simulation_->rules()) {
            return false;
        }
        if (const auto held = c->items.find(s.thrown); held == c->items.end() || held->second <= 0) {
            return false;
        }
        if (s.host != sim::kNoEntity && !s.falling) {
            if (const sim::Character* in = simulation_->character(s.host); in && !sim::dead(*in)) {
                return false;
            }
        }
        const formats::Vec3& feet = p->feet();
        const float top = p->eye()[2];
        const float z = std::clamp(s.position[2], feet[2], top);
        if (std::hypot(s.position[0] - feet[0], s.position[1] - feet[1], s.position[2] - z) > 24.0f) {
            return false;
        }
        const auto def = simulation_->rules()->item_defs.find(s.thrown);
        if (def == simulation_->rules()->item_defs.end()) {
            return false;
        }
        int& rounds = c->magazines.try_emplace(s.thrown, std::max(def->second.magazine, 1)).first->second;
        if (rounds < std::max(def->second.magazine, 1)) {
            ++rounds;
        } else if (int& carried = c->ammo[s.thrown]; carried < simulation_->rules()->ammo_cap(s.thrown)) {
            ++carried;
        } else {
            return false;
        }
        std::cout << "picked up " << s.thrown << " (" << rounds << " in hand)\n";
        return true;
    }
    // What a shot's pellets met, struck (docs/scripting/melee.md#a-shots-damage):
    // the instant pellets of a volley, or a bolt that got there (one pellet
    // of `pellet_count`). `tracers`: draw the pellets' tracers.
    void resolve_shot(sim::Player& player, const std::vector<ShotPellet>& pellets, float pellet_count,
                      const sim::MeleeWeapon& shot_weapon, const std::string& gun,
                      const sim::KnockbackDistances& gun_knockback, float skill, bool tracers) {
        using Pellet = ShotPellet;
        const formats::Vec3 eye = player.eye();
        const sim::Character* me = player.character();
        // What the pellets met, counted: each thing struck is struck once,
        // by the share of the pellets that met it (FireBullets gathers them,
        // 0x10268b9a, then RangedDamage for each with hits / pellets).
        std::map<sim::EntityId, int> struck;            // Living NPCs and props, by pellets.
        std::map<sim::EntityId, const Pellet*> last_on; // The last pellet on each.
        for (const Pellet& p : pellets) {
            push_ragdoll(player, p.from, p.t.fraction < 1.0f ? p.t.end : p.end);
            // Its tracer, from a little ahead of the eyes (FX_PlayerTracer's
            // start: the source plus 4 along the view, half a unit down).
            if (tracers) {
                const formats::Vec3 source{p.from[0] + p.dir[0] * 4.0f, p.from[1] + p.dir[1] * 4.0f,
                                           p.from[2] + p.dir[2] * 4.0f - 0.5f};
                add_tracer(source, p.at ? *p.at : (p.t.fraction < 1.0f ? p.t.end : p.end), true, settings_.time);
            }
            const bool living = p.victim && !sim::dead(*p.victim);
            if (living || (!p.victim && p.t.fraction < 1.0f && p.t.entity > 0 && p.e)) {
                ++struck[p.id];
                last_on[p.id] = &p;
            }
        }
        // The props struck: the lethality times the Dmg's number, by the
        // share of the pellets, unsoaked (RangedDamage's plain damage,
        // 0x10268706; sim::ranged_damage), once a thing, on its last
        // pellet's line.
        std::map<sim::EntityId, bool> prop_took;
        for (const auto& [id, hits] : struck) {
            const Pellet& p = *last_on[id];
            if (p.victim) {
                continue;
            }
            const float share = static_cast<float>(hits) / pellet_count;
            const float points = me ? sim::ranged_damage(*me, shot_weapon, share)
                                    : static_cast<float>(shot_weapon.damage.dice) * share;
            prop_took[id] = strike_prop(player, id, shot_weapon, points, {p.from, p.t.end});
        }
        // Each pellet's impact where it met the world or a prop. A prop that
        // takes the damage, norm; one that takes none, soak. The world:
        // *OpenBL's* norm, the surface's own bullet_norm_impact (the
        // original's world takes no damage, so its shots count as soaked and
        // play default's bullet_soak_impact1.wav). *OpenBL's:* every pellet
        // makes its impact and hole; the original's volley makes one for each
        // thing struck, on the last pellet's line (docs/scripting/damage.md,
        // oddity 7).
        bool world_hit = false;
        for (const Pellet& p : pellets) {
            if (p.victim || p.t.fraction >= 1.0f) {
                continue;
            }
            const bool world = p.t.entity <= 0 || !p.e;
            const auto took = prop_took.find(p.id);
            const bool norm = world || (took != prop_took.end() && took->second);
            world_hit = world_hit || world;
            show_impact(surface_hit(p.t), gun, norm ? sim::ImpactOutcome::Norm : sim::ImpactOutcome::Soak);
            bullet_hole(p.t, gun);
        }
        for (const auto& [id, took] : prop_took) {
            if (took) {
                std::cout << ": hits " << simulation_->entity(id)->classname();
            }
        }
        bool npc_hit = false;
        for (const auto& [id, hits] : struck) {
            const Pellet& last = *last_on[id];
            sim::Character* victim = last.victim;
            const sim::Entity* e = last.e;
            if (!victim || !me || !e) {
                continue;
            }
            npc_hit = true;
            simulation_->perception().note_player_action(sim::kObfuscateAttackingNotStealth);
            npc_combat_.provoke(*simulation_, id);
            zombies_.provoke(id);
            tzimisce_.provoke(id);
            tzimisce_headclaw_.provoke(id);
            ming_xiao_.provoke(id);
            const bool zombie = sim::zombie_class(e->classname());
            const bool werewolf = sim::werewolf_class(e->classname());
            // (The first Tzimisce creation: no reaction to play, no flight;
            // game::Tzimisce. The second: knocked back, but no flight. Ming
            // Xiao: no flight, game::MingXiao.)
            const bool creation = sim::tzimisce_creation_class(e->classname());
            const bool headclaw = sim::tzimisce_headclaw_class(e->classname());
            const bool ming = sim::ming_xiao_class(e->classname());
            // (Her severed tentacles: their damage forces their flinch,
            // game::MingXiaoTentacle.)
            const bool tentacle = sim::ming_xiao_tentacle_class(e->classname());
            // The share of the pellets that met it (the damage info's scale).
            // A zombie's head replaces it with zombie_headshot_mod (10)
            // (CNPC_VZombie::TraceAttack, 0x103e0430), and blood bursts from
            // its head. *OpenBL's:* the head is the last pellet's on it (the
            // original's, the volley's last pellet's line).
            float multiplier = static_cast<float>(hits) / pellet_count;
            if (zombie && last.group == 1) {
                multiplier = sim::kZombieHeadshotMod;
                const formats::Vec3 zat = e->position();
                sim::World::ExplosionEffect fx;
                fx.origin = {zat[0], zat[1], zat[2] + 64.0f};
                fx.particle = "zombie_headshot_dmg_emitter";
                fx.particle_seconds = 2.0f;
                simulation_->request_explosion_effect(std::move(fx));
            }
            const sim::RangedHit h = sim::ranged_damage(*me, *victim, shot_weapon, multiplier, melee_rng_);
            const float points = h.damage;
            static const char* const kGroups[] = {"", " in the head", " in the chest", " in the stomach", " in the left arm",
                                                  " in the right arm", " in the left leg", " in the right leg"};
            std::cout << ": hits " << (e->targetname().empty() ? e->classname() : e->targetname());
            if (last.group > 0 && last.group < 8) {
                std::cout << kGroups[last.group];
            }
            // (Dice; the last pellet's hit group and place, as TraceAttack
            // leaves them for the damage.)
            const bool killed = simulation_->hurt_npc(id, points, shot_weapon.damage.bits, player.id(),
                                                      {true, false, last.group, last.at ? *last.at : last.t.end});
            criminal_attack(gun);
            if (!killed && !zombie && !werewolf && !creation && !headclaw && !ming && !tentacle &&
                !npc_combat_.armed(*simulation_, id)) {
                npc_reactions_.struck(*simulation_, npc_actions_, id, fight_clock_);
            }
            // Each pellet's impact on the hitbox it met (RangedDamage,
            // 0x10268330): norm with damage done, soak with none.
            for (const Pellet& p : pellets) {
                if (p.id != id || p.victim != victim) {
                    continue;
                }
                const ImpactHit hit = character_hit(id, static_cast<std::int32_t>(id), std::string(e->value("model")),
                                                    p.at ? *p.at : p.t.end, {-p.dir[0], -p.dir[1], -p.dir[2]}, p.bone);
                show_impact(hit, gun, points > 0 ? sim::ImpactOutcome::Norm : sim::ImpactOutcome::Soak);
                body_mark(hit, static_cast<std::int32_t>(id), gun, points <= 0);
            }
            // Blood behind it, by the attack value; none for less than a
            // point, nor for a shot in the head that kills (the NPC's
            // TraceAttack, 0x10266780).
            if (points >= 1.0f && !(last.group == 1 && killed)) {
                bleed(last.at ? *last.at : last.t.end, last.dir, gun_bleed_bits(gun),
                      static_cast<float>(h.lethality), id);
            }
            // Knocked back by how near the shot came from (0x1029fbe0, on
            // its way in, before the damage): within the gun's
            // MajorKnockbackDist flying, within MinorKnockbackDist a small
            // one, else not at all; never a template with
            // Disallow_Knockbacks (Tutorial_Jack, the zombies, the bosses).
            const sim::NpcHull hull = sim::npc_hull(*e);
            const formats::Vec3 at = e->position();
            const float far = std::hypot(at[0] + (hull.mins[0] + hull.maxs[0]) * 0.5f - eye[0],
                                         at[1] + (hull.mins[1] + hull.maxs[1]) * 0.5f - eye[1],
                                         at[2] + (hull.mins[2] + hull.maxs[2]) * 0.5f - eye[2]);
            const sim::ShotKnockback knockback = victim->knockbacks ? gun_knockback.at(far) : sim::ShotKnockback::None;
            if (knockback != sim::ShotKnockback::None || killed) {
                npc_combat_.interrupt(id);
            }
            if (!zombie && !werewolf && !creation && !tentacle &&
                (knockback != sim::ShotKnockback::None || killed)) {
                std::array<std::vector<std::string>, 4> kinds;
                if (knockback != sim::ShotKnockback::None) {
                    static constexpr const char* kSides[] = {"BACK", "LEFT", "FORWARD", "RIGHT"};
                    for (std::size_t s = 0; s < kinds.size(); ++s) {
                        kinds[s] = {std::string(sim::knockback_activity(knockback)) + kSides[s]};
                    }
                }
                // (A flying one is thrown as a blow's is, by the weapon feat:
                // OpenBL's.)
                const std::string played = npc_actions_.react(
                    *simulation_, id, player.feet(), sim::DefenderReaction::Hit,
                    knockback != sim::ShotKnockback::None ? &kinds : nullptr, {}, killed,
                    knockback == sim::ShotKnockback::Flying ? skill : 0.0f, fight_clock_, melee_rng_);
                if (headclaw && !played.empty()) {
                    tzimisce_headclaw_.interrupt(id);
                }
                if (!played.empty()) {
                    crouchers_.interrupt(id);
                }
            }
            if (killed && !werewolf && (!zombie || game::Zombies::ragdolls(*e))) {
                if (characters_) {
                    characters_->set_weapon(static_cast<std::int32_t>(id), {});
                }
                dying_[id] = {last.dir[0] * 80.0f, last.dir[1] * 80.0f, 20.0f}; // Limp, pushed by the shot.
            }
            std::cout << (pellet_count > 1.0f ? " (" + std::to_string(hits) + " of " + std::to_string(std::lround(pellet_count)) +
                                                   " pellets)"
                                             : std::string())
                      << ", lethality " << h.lethality << " - soak " << h.soak << " - defence " << h.defense << " = "
                      << h.through << ", " << static_cast<int>(points) << " damage, " << sim::hit_points(*victim)
                      << " of " << victim->current("Max_Health") << " left" << (killed ? ": dead" : "");
        }
        if (!npc_hit && prop_took.empty()) {
            std::cout << (world_hit ? ": hits the world" : ": misses");
        }
        std::cout << "\n";
    }
    bool gun_ready_ = false;
    std::string gun_view_model_, vm_activity_;
    std::uint32_t vm_restart_ = 0;
    float vm_started_ = -1.0f; // When vm_activity_ began (fight_clock_).
    std::optional<render::ViewModel> view_model_;
    // The hands' activities (hands_activity): those the hands model has,
    // and the readied gun's translations so far.
    game::ActivitySet hands_activities_;
    std::string hands_activities_model_, hands_translated_gun_;
    std::map<std::string, std::string, std::less<>> hands_translated_;
    // The body's gun layer (body_layer): its sequence, when it began
    // (fight_clock_) and how long it lasts on that clock.
    struct BodyLayer {
        std::string name;
        float start = 0.0f, seconds = 0.0f;
    };
    std::optional<BodyLayer> body_layer_;
    sim::MeleeWeapon gun_weapon_;
    float gun_rate_ = 0.5f, next_shot_ = 0;
    // Its fire mode (0 Primary, 1 PrimaryMode2), that mode's activation,
    // its Toggle_Primary_Mode activation (npos: none), and whether it fires
    // while held (allow_autofire).
    int gun_mode_ = 0;
    std::size_t gun_attack_ = 0, gun_toggle_ = std::string_view::npos;
    bool gun_autofire_ = false;
    float next_secondary_ = 0; // When TAB may zoom or toggle again.
    // A scoped gun's zoom (docs/scripting/melee.md#zoom): its
    // Zoom_Out_Loop activation (npos: none), its Scope_Ranges and the place
    // in them (the weapon's +0x914), the zoomed shot's dice and rounds
    // (that block's), the sway, and the camera's own fov and mouse speed
    // while zoomed (0: not zoomed).
    std::size_t gun_zoom_block_ = std::string_view::npos;
    std::vector<int> gun_scopes_;
    int zoom_index_ = 0;
    sim::MeleeWeapon zoom_weapon_;
    int zoom_cost_ = 1, zoom_pellets_ = 1;
    sim::ScopeSway scope_sway_;
    float unzoomed_fov_ = 0, unzoomed_dpp_ = 0;
    int target_iff_ = 0; // The crosshair's m_targetIFF (ui::Hud::Crosshair::iff).
    sim::EntityId gun_target_ = sim::kNoEntity; // The gun's m_hEntTgt (ui::Hud::Crosshair::interactive).
    // The readied gun's Ammo_Cost (rounds a shot takes) and Ammo_Fired
    // (pellets a shot fires).
    int gun_cost_ = 1, gun_pellets_ = 1;
    sim::KnockbackDistances gun_knockback_; // Its Major/MinorKnockbackDist.
    // The reload under way (docs/scripting/melee.md#reloading): when its
    // animation ends (the world's clock); a round-at-a-time gun's
    // (reload_single), whether the animation was ACT_VM_RELOAD_BEGIN, and
    // whether fire was pressed with rounds in (it ends after this round).
    bool reloading_ = false, reload_began_ = false, reload_stop_ = false;
    float reload_until_ = 0;
    float draw_until_ = 0; // The readied gun's draw ends.
    bool talk_take_back_ = false; // A conversation put a weapon away (player +0x1e01).
    bool holster_flag_ = false;   // inven_holster's dontunholster flag (0x106e7e90).
    bool gun_singly_ = false, gun_auto_reload_ = true, gun_auto_switch_ = true;
    // The player's ranged accuracy (docs/scripting/melee.md#ranged-accuracy):
    // the readied gun's Crosshair* sizes, and the item in hand it was last
    // updated for (another restarts it).
    sim::RangedAccuracy accuracy_;
    sim::CrosshairSizes gun_sizes_;
    std::string accuracy_item_;
    // The readied gun's Kick* keys, and the player's view punch they kick
    // (docs/scripting/melee.md#recoil).
    sim::GunKick gun_kick_;
    sim::ViewPunch punch_;
    int gun_size_ = 1;
    std::string gun_model_;
    int no_magazine_ = 0; // Without a character to keep them.
    std::vector<sim::World::InfobarMessage> infobars_;
    // Rounds in a gun's magazine: the character keeps them (a save's guns
    // come with theirs); a gun not yet in it is full.
    int& magazine(const std::string& gun) {
        sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        sim::Character* c = p ? p->character() : nullptr;
        if (!c) {
            return no_magazine_;
        }
        return c->magazines.try_emplace(gun, gun_size_).first->second;
    }

public:
    std::map<std::string, int> magazines() const override {
        std::map<std::string, int> out;
        const sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        if (const sim::Character* c = p ? p->character() : nullptr) {
            for (const auto& [gun, rounds] : c->magazines) {
                out[gun] = rounds;
            }
        }
        return out;
    }
    std::vector<sim::World::InfobarMessage> take_infobars() override { return std::exchange(infobars_, {}); }
    bool frenzying() const override { return simulation_ && simulation_->frenzy().frenzying(); }
    void set_panel(std::optional<PanelRequest> panel) override { panel_ = std::move(panel); }
    const rhi::Texture* panel_texture() const override {
        return panel_ && panel_drawn_ && panel_target_ ? &panel_target_->texture() : nullptr;
    }
    std::string body_model() const override {
        // (Before the first walk sets it: from the player's character.)
        const sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        if (body_model_.empty() && p && p->character() && simulation_->rules()) {
            return game::player_body_model(*simulation_->rules(), *p->character(), p->character()->armor_index());
        }
        return body_model_;
    }
    // The model panel: its model posed and drawn into its own target, before
    // anything else this frame. The camera: the model's front toward it
    // (its x axis into the view, as the panel's turns of -90 about x and z
    // make it); the character screen's 190 units off, 32 right, 20 down,
    // tilted 8 degrees; the inventory's at the distance that fits the
    // model's box, its diameter across (twice the farther side from its
    // origin) and its height, times modelpanel_scalar (1.2), into the view
    // of modelpanel_fov (35). Lit by a point light 60, 30, 60 from its
    // middle, (0.8, 0.8, 1.0), range 200, no falloff
    // (modelpanel_light_x/y/z; 0x1018ba96).
    // *OpenBL's:* the projection (the original's calls were not read to the
    // end: its fit and its two modes' matrices), the ambient light.
    void draw_panel(rhi::CommandList& cmd, float time) {
        panel_drawn_ = characters_ && draw_model_panel(device_, cmd, *characters_, *materials_, settings_.light_scale,
                                                       settings_.envmaps, settings_.bumpmaps, record_.panel, panel_target_,
                                                       panel_size_, time);
    }
    std::optional<PanelRequest> panel_;
    std::unique_ptr<rhi::RenderTarget> panel_target_;
    std::pair<std::uint32_t, std::uint32_t> panel_size_{};
    bool panel_drawn_ = false;
    // The view goes red (CViewRender::DrawRedVision's test, 0x1019f559):
    // Protean active, the frenzy bar filled (a frenzy under way), or the
    // frenzy's embrace.
    bool red_vision() const override {
        if (!simulation_) {
            return false;
        }
        const sim::Player* p = simulation_->player();
        const sim::Character* c = p ? p->character() : nullptr;
        return simulation_->frenzy().frenzying() || simulation_->frenzy().grapple() ||
               (c && c->current("Active_Protean") >= 1);
    }
    // The feed under way, for the feeding bar: its victim's blood, its blood
    // when full (m_iClientFeedMaxBloodPool), the time between pulses. Sent
    // while the player holds anyone, the release included (vampire.dll
    // 0x10175b1d: the grapple partner's BloodPool), so a victim drained
    // sends its 0, which hides the bar; until 2026-12-21 OpenBL stopped with
    // the feed, and the bar stayed 3 s at its last sliver.
    std::optional<ui::Hud::FeedReading> feed_reading() const override {
        const sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        const sim::EntityId held = !p                                   ? sim::kNoEntity
                                   : p->feeding() != sim::kNoEntity     ? p->feeding()
                                   : feed_animation_.zombie()           ? sim::kNoEntity
                                                                        : feed_animation_.victim();
        if (held == sim::kNoEntity) {
            return std::nullopt;
        }
        const sim::Character* victim = simulation_->character(held);
        if (!victim) {
            return std::nullopt;
        }
        return ui::Hud::FeedReading{victim->current("BloodPool"), victim->current("BloodPool_Max"), p->feed_interval()};
    }
    // The frenzy's counter, as the FrenzyBar message sends it (10 to 0).
    int frenzy_count() const override { return simulation_ ? simulation_->frenzy().count() : 0; }
    std::optional<float> grab_left() const override {
        const sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        return p ? p->grab_left(*simulation_) : std::nullopt;
    }
    std::string wielded() const override { return wielded_; }
    // The item in hand's (C_BaseCombatWeapon::DrawCrosshair, client.dll
    // 0x1009b9e0): a "crosshair" sprite (item_w_unarmed's ring) as it is;
    // else, with uses_accuracycursors, the guns' accuracy crosshair; else
    // none (the fists and melee weapons have their crosshairs commented out).
    ui::Hud::Crosshair crosshair() const override {
        const sim::Player* p = simulation_ ? simulation_->player() : nullptr;
        if (!p || !simulation_->rules()) {
            return {};
        }
        const auto& items = simulation_->rules()->item_defs;
        const auto item = items.find(p->active_weapon());
        if (item == items.end()) {
            return {};
        }
        const formats::ItemDef& d = item->second;
        ui::Hud::Crosshair c;
        // m_bDrawCrosshair cleared (vampire.dll 0x10174a89; docs/UI.md#crosshair):
        // the player busy (a lock, a sign or a bomb site in use, the view
        // given to a camera), in a pair (feeding; held by a zombie) or
        // driven by a controller NPC (the frenzy's shadow).
        c.hidden = busy() || (p->character() && p->character()->paired) || p->grabbed_by() != sim::kNoEntity ||
                   simulation_->player_controller() != sim::kNoEntity;
        if (!d.sprite_crosshair.empty()) {
            c.sprite = d.sprite_crosshair;
            c.lit = d.sprite_crosshair_lit;
        } else if (d.uses_accuracy_cursors) {
            c.accuracy = true;
            c.middle = d.crosshair_x;
            c.piece = d.crosshair_up;
            c.zero = d.crosshair_zero;
            c.size = accuracy_.shown();
            c.zoomed = zoom_fov() > 0;
            c.iff = target_iff_;
            if (gun_target_ != sim::kNoEntity) {
                c.interactive = d.crosshair_interactive;
            }
        }
        return c;
    }
    std::vector<game::BossBars::Bar> bosses() const override { return boss_bars_.bars(); }
    std::vector<game::DamageFloaters::Drawn> floaters() const override { return floaters_drawn_; }
    sim::EntityId stealth_target() const override { return stealth_target_; }
    std::string stealth_shot() const override {
        return stealth_kill_.shot(fight_clock_) ? stealth_shot_ : std::string();
    }
    std::tuple<std::string, int, int> readied_gun() const override {
        if (!gun_ready_) {
            return {};
        }
        const auto mags = magazines();
        const auto it = mags.find(readied_gun_);
        return {readied_gun_, it != mags.end() ? it->second : gun_size_, gun_size_};
    }

private:
    std::string wielded_ = "item_w_fists";
    std::pair<int, std::string> last_held_{0, {}}; // What lastinv takes back (in_hand()'s).
    // What was held when the claws came out, for when they go (wield_update):
    // 0 the empty hands, 1 the melee weapon readied, 2 a gun; the melee
    // weapon chosen either way, and the gun.
    struct HeldBefore {
        int kind = 0;
        std::string melee, gun;
    };
    std::optional<HeldBefore> held_before_;
    std::pair<int, std::string> ladder_item_{0, {}}; // In hand before the ladder (in_hand()'s).
    // The last attack (a swing, a shot): the weapon is readied 5 s after it.
    float last_attack_ = -1e9f;
    std::string stance_shown_; // The stance last printed.
    // The activities the player's body model carries (its weapon stances').
    game::ActivitySet body_activities_;
    std::string body_activities_model_;
    bool was_on_ladder_ = false;         // For the console's ladder lines.
    std::vector<std::string> item_menu_; // The weapon menu open: what it offers (empty: closed).
    int menu_kind_ = 0;                  // Which: 1 melee (F1), 2 ranged (F2), 3 armour (F3).
    std::string readied_gun_;            // The F2 menu's pick (F3's is the character's armour).
    std::size_t menu_pick_ = 0;          // Its highlighted one.

public:
    std::tuple<std::vector<std::string>, std::size_t, std::string, std::string> item_menu() const override {
        // In use: the weapon in hand (the gun readied, else the melee weapon
        // when readied), or the armour worn.
        const std::string worn = worn_armor();
        const std::string& active = menu_kind_ == 3 ? worn : gun_ready_ ? readied_gun_ : fists_ ? wielded_ : worn;
        return {item_menu_, menu_pick_, menu_kind_ == 2 ? "rangedweapons" : menu_kind_ == 3 ? "armors" : "meleeweapons",
                menu_kind_ == 3 || gun_ready_ || fists_ ? active : std::string()};
    }

private:
    std::string wield_model_;
    bool player_female_ = false;
    game::MeleeMoves melee_moves_;
    // Moves replaced while the fighter or a knockdown still plays one of
    // theirs (a weapon wielded mid-knockback): kept until both are done,
    // as those hold pointers into them. A deque: its elements never move.
    std::deque<game::MeleeMoves> retired_moves_;
    game::MeleeFighter fighter_;
    game::NpcActions npc_actions_{gfs_};
    // The NPCs' bodies in their dispositions' stances, idle and talking
    // (docs/ANIMATION.md#conversation-stances), and the conversation
    // (converse()).
    game::NpcBodies bodies_{
        [this](sim::EntityId id, std::string_view label) -> std::optional<game::StanceSequence> {
            const auto s = npc_actions_.sequence(*simulation_, id, label);
            return s ? std::optional(game::StanceSequence{s->label, s->duration, s->looping}) : std::nullopt;
        },
        [this](sim::EntityId id) -> std::optional<game::StanceSequence> {
            const auto s = npc_actions_.heaviest(*simulation_, id, "ACT_IDLE");
            return s ? std::optional(game::StanceSequence{s->label, s->duration, s->looping}) : std::nullopt;
        }};
    std::uint64_t bodies_signature_ = 0;
    std::uint32_t talk_shown_ = 0; // The talker's body's number last logged.
    // The NPCs that may idle in stances: of a class that does, not going
    // about interesting places (use_interesting: places_ has those).
    std::vector<sim::EntityId> stance_npcs_;
    std::size_t stance_npcs_counted_ = 0;
    // What each entity's drawn sequence came from (NpcActions or its body)
    // and its number there, with the number handed to the renderer.
    std::map<std::size_t, std::pair<std::uint64_t, std::uint32_t>> sequence_stamps_;
    std::vector<sim::EntityId> animated_props_;           // Entities with a sequence to pose them by.
    std::vector<sim::EntityId> armed_npcs_;               // NPCs holding a weapon (arm_npc).
    std::vector<sim::EntityId> wielders_;                 // NPCs with a weapon in hand to show (arm_npc).
    std::set<sim::EntityId> holstered_;                   // Theirs put away (check_weapon).
    std::map<sim::EntityId, sim::NpcState> weapon_states_; // Their states when last looked at.
    std::set<sim::EntityId> fortitude_struck_; // Bodies drawn in Fortitude's blow material now.
    std::map<sim::EntityId, std::string> worn_ornaments_; // By wearer: the ornament's model.
    std::uint32_t sequence_stamp_ = 0;
    Conversation conversation_;
    sim::EntityId conversing_ = sim::kNoEntity;
    bool conversation_begins_ = false;
    std::uint64_t conversed_line_ = 0;
    float voice_mark_ = -1.0f; // The line's events up to here have been seen.
    // The line's python events, and the voice time up to which they have run.
    std::shared_ptr<const std::vector<formats::VcdEvent>> python_events_;
    float python_mark_ = -1.0f;
    bool line_interrupted_ = false;
    // Seconds a gesture takes to fade when its line is cut short or another
    // begins (OpenBL's; the original drops it in one frame).
    static constexpr float kGestureCut = 0.3f;
    std::optional<std::vector<game::DispositionParams>> disposition_params_;
    // The NPCs' eyes, kept as their glances and looks are.
    std::map<sim::EntityId, game::EyeGaze> gazes_;
    std::vector<sim::EntityId> eyed_npcs_; // Every character NPC, found as the map makes them.
    std::size_t eyed_npcs_counted_ = 0;
    float gaze_time_ = 0;

    // Where the NPCs in view look (docs/ANIMATION.md#eyes): the one talked
    // to at the player's eyes, or into the camera for a shot with DialogPOV;
    // one fighting at the player; an idle one at whoever is nearest ahead of
    // it, a few seconds at a time; each glancing aside now and then.
    void update_gaze(float time) {
        const float dt = std::clamp(time - gaze_time_, 0.0f, 0.1f);
        gaze_time_ = time;
        for (; eyed_npcs_counted_ < simulation_->entity_count(); ++eyed_npcs_counted_) {
            const auto id = static_cast<sim::EntityId>(eyed_npcs_counted_);
            const sim::Entity* e = simulation_->entity(id);
            if (e && sim::npc_character_class(e->classname())) {
                eyed_npcs_.push_back(id);
            }
        }
        if (!disposition_params_) {
            disposition_params_ = game::resolve_dispositions(session_.dispositions());
        }
        const sim::Player* player = simulation_->player();
        std::optional<formats::Vec3> player_eye;
        if (player) {
            const auto eye = player->eye(); // Its EyePosition: lower when it crouches.
            player_eye = formats::Vec3{eye[0], eye[1], eye[2]};
        }
        // What an idle NPC may look at: the NPCs about, and the player.
        std::vector<game::LookCandidate> candidates;
        std::vector<std::pair<sim::EntityId, render::CharacterRenderer::Eyes>> seen;
        for (const sim::EntityId id : eyed_npcs_) {
            const sim::Entity* e = simulation_->entity(id);
            const sim::Character* c = simulation_->character(id);
            if (!e || e->removed() || e->hidden() || (c && sim::dead(*c))) {
                if (gazes_.erase(id) != 0) {
                    characters_->set_view_target(static_cast<std::int32_t>(id), std::nullopt);
                }
                continue;
            }
            const formats::Vec3 at = e->position();
            const auto eyes = characters_->in_view(static_cast<std::int32_t>(id))
                                  ? characters_->eyes(static_cast<std::int32_t>(id))
                                  : std::nullopt;
            candidates.push_back({id, eyes ? eyes->position : formats::Vec3{at[0], at[1], at[2] + 64.0f}, at});
            // Near enough for its eyes to show (the original slows the look
            // of NPCs past 533 units to a second and more between updates).
            if (eyes && (!player_eye || std::hypot(at[0] - (*player_eye)[0], at[1] - (*player_eye)[1]) < 1200.0f)) {
                seen.emplace_back(id, *eyes);
            }
        }
        if (player && player_eye && !simulation_->perception().obfuscated(*simulation_)) {
            candidates.push_back({player->id(), *player_eye, player->feet()});
        }
        for (const auto& [id, eyes] : seen) {
            auto& gaze = gazes_.try_emplace(id, static_cast<std::uint32_t>(id) * 2246822519u + 3u).first->second;
            if (!disposition_params_->empty()) {
                const auto [name, level] = session_.disposition_of(id);
                gaze.set_disposition((*disposition_params_)[game::find_disposition(*disposition_params_, name, level)]);
            }
            const sim::Entity* e = simulation_->entity(id);
            game::Look look;
            look.candidates = candidates;
            look.origin = e->position();
            look.body_yaw = e->yaw();
            look.self = id;
            if (id == conversing_) {
                look.partner = conversation_.look_at ? conversation_.look_at : player_eye;
            } else if (npc_combat_.fighting(id)) {
                look.enemy = player_eye;
            } else if (const sim::EntityId talker = places_.listening_to(*simulation_, id); talker != sim::kNoEntity) {
                // At a place of a conversation: the one talking there.
                for (const game::LookCandidate& c : candidates) {
                    if (c.id == talker) {
                        look.partner = c.eye;
                    }
                }
            } else if (const auto next = scripted_.waypoint(id)   ? scripted_.waypoint(id)
                                         : patrols_.waypoint(id) ? patrols_.waypoint(id)
                                                                 : places_.waypoint(id)) {
                look.waypoint = formats::Vec3{(*next)[0], (*next)[1], eyes.position[2]}; // At its eyes' height.
            }
            characters_->set_view_target(static_cast<std::int32_t>(id),
                                         gaze.update(time, dt, eyes.position, eyes.forward, look));
        }
    }

    // The NPCs' game systems, once a frame on the world's clock (slowed by
    // Celerity; stopped while paused), whether the player walks, talks or
    // has a screen up, as the original's server runs on: fights and their
    // blows on the player, reactions, the cops, the sequences played.
    float npc_time_ = -1.0f;
    void update_npcs(float time) {
        const float dt = npc_time_ < 0.0f ? 0.0f : std::clamp(time - npc_time_, 0.0f, 0.1f);
        // --hurt-npc: the NPCs named take their damage as its time comes.
        for (const std::string& spec : npc_hurts_) {
            const auto c1 = spec.find(',');
            const auto c2 = c1 == std::string::npos ? c1 : spec.find(',', c1 + 1);
            const float at = c2 == std::string::npos ? 0.0f : static_cast<float>(std::atof(spec.c_str() + c2 + 1));
            if (c1 == std::string::npos || !(at <= time && (npc_time_ < 0.0f || at > npc_time_))) {
                continue;
            }
            const sim::Player* by = simulation_->player();
            // By name, else by class (the unnamed pedestrians: npc_VPedestrian).
            std::vector<sim::EntityId> named = simulation_->find_by_name(spec.substr(0, c1));
            if (named.empty()) {
                named = simulation_->find_by_class(spec.substr(0, c1));
            }
            const auto c3 = c2 == std::string::npos ? c2 : spec.find(',', c2 + 1);
            sim::HurtFrom from;
            if (c3 != std::string::npos) {
                from.group = std::atoi(spec.c_str() + c3 + 1);
            }
            for (const sim::EntityId id : named) {
                const bool died = simulation_->hurt_npc(id, static_cast<float>(std::atof(spec.c_str() + c1 + 1)), 0,
                                                        by ? by->id() : sim::kNoEntity, from);
                std::cout << "hurt-npc: " << spec.substr(0, c1) << (died ? " dies" : " hurt") << std::endl;
            }
        }
        // --hurt AMOUNT,BITS,SECONDS: the player's, as its time comes.
        for (const std::string& spec : player_hurts_) {
            const auto c1 = spec.find(',');
            const auto c2 = spec.find(',', c1 + 1);
            const float at = static_cast<float>(std::atof(spec.c_str() + c2 + 1));
            if (!(at <= time && (npc_time_ < 0.0f || at > npc_time_))) {
                continue;
            }
            if (sim::Player* player = simulation_->player()) {
                const int taken = player->hurt(*simulation_, static_cast<float>(std::atof(spec.c_str())),
                                               std::atoi(spec.c_str() + c1 + 1));
                std::cout << "hurt: " << taken << " taken" << std::endl;
            }
        }
        // --zombie-grab: the nearest zombie out of the ground, alive, set
        // 40 units in front of the player, facing them, grabs them.
        if (zombie_grab_at_ >= 0.0f && time >= zombie_grab_at_) {
            zombie_grab_at_ = -1.0f;
            if (sim::Player* player = simulation_->player()) {
                sim::EntityId best = sim::kNoEntity;
                float nearest = 1e30f;
                for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
                    const sim::Entity* e = simulation_->entity(id);
                    const sim::Character* c = simulation_->character(id);
                    if (!e || e->removed() || e->hidden() || !sim::zombie_class(e->classname()) || !c || sim::dead(*c) ||
                        zombies_.buried(id)) {
                        continue;
                    }
                    const formats::Vec3 at = e->position(), feet = player->feet();
                    if (const float d = std::hypot(at[0] - feet[0], at[1] - feet[1]); d < nearest) {
                        nearest = d;
                        best = id;
                    }
                }
                if (sim::Entity* z = simulation_->entity(best)) {
                    const float yaw = player->facing() * 3.14159265f / 180.0f;
                    const formats::Vec3 feet = player->feet();
                    z->place(*simulation_, {feet[0] + 40.0f * std::cos(yaw), feet[1] + 40.0f * std::sin(yaw), feet[2]},
                             player->facing() + 180.0f);
                    zombie_grabs(*player, best);
                    std::cout << "zombie-grab: " << best << (player->grabbed_by() == best ? " has the player" : " could not grab")
                              << std::endl;
                } else {
                    std::cout << "zombie-grab: no zombie up" << std::endl;
                }
            }
        }
        npc_time_ = time;
        const float bolt_dt = std::clamp(time - fight_clock_, 0.0f, 0.1f);
        fight_clock_ = time;
        Profile::Lap lap;
        if (sim::Player* player = simulation_->player()) {
            // The player's bolts on their way (the world's clock, slowed
            // with it).
            update_player_bolts(*player, bolt_dt);
            for (game::NpcCombat::Landed& l : npc_combat_.take_landed()) {
                stick_bolt(l.number, l.model, l.particles, l.position, l.direction, l.entity, -1);
            }
            update_stuck_bolts(bolt_dt);
            // Celerity 3 and up: others' bullets fly where the player can see
            // them, slower (docs/scripting/disciplines.md#celerity).
            static constexpr float kSlowBullets[6] = {0, 0, 0, 1.1f, 1.3f, 1.5f};
            const int level =
                player->character() ? std::clamp(player->character()->current("Active_Celerity"), 0, 5) : 0;
            npc_combat_.set_slow_bullets(kSlowBullets[level]);
            npc_combat_.set_player_gun(gun_ready_ && !readied_gun_.empty());
            for (const game::NpcBlow& blow : npc_combat_.update(*simulation_, npc_actions_, *player, time, melee_rng_)) {
                if (blow.victim != sim::kNoEntity) {
                    resolve_blow_on_npc(blow);
                } else {
                    resolve_npc_blow(*player, blow);
                }
            }
            if (npc_combat_.fighting_anyone(*simulation_)) {
                simulation_->note_combat(); // The schemes' combat music.
            }
            lap("npcs: combat");
            npc_reactions_.update(*simulation_, npc_actions_, npc_combat_, *player, time, dt, melee_rng_);
            lap("npcs: reactions");
            // Comforting (docs/scripting/squads.md#comfort): the victims of
            // the comfort hits under way are the list.
            {
                std::vector<sim::EntityId> listed;
                for (const sim::DisciplineHit& h : simulation_->discipline_hits().hits()) {
                    if (h.comfort) {
                        listed.push_back(h.target);
                    }
                }
                game::NpcComfort::Senses cs;
                cs.idle = [this](sim::EntityId id) {
                    const game::NpcOwner o = owner(id);
                    return o == game::NpcOwner::Idle || o == game::NpcOwner::Patrolling ||
                           o == game::NpcOwner::Visiting || o == game::NpcOwner::Following;
                };
                cs.interrupted = [this](sim::EntityId id) {
                    const sim::Player* p = simulation_->player();
                    return npc_combat_.fighting(id) || npc_reactions_.handling(id) || discipline_victims_.held(id) ||
                           npc_fires_.burning(id) || talking(id) || scripted_.possessed(id) || choreo_.held(id) ||
                           feed_animation_.victim() == id || stealth_kill_.victim() == id || (p && p->feeding() == id);
                };
                comfort_.update(*simulation_, npc_actions_, listed, cs, time, dt, melee_rng_);
                for (const std::string& line : comfort_.take_log()) {
                    std::cout << "comfort: " << line << "\n";
                }
            }
            // The Chang brothers' own moves (docs/scripting/chang_brothers.md).
            chang_.update(*simulation_, npc_actions_, npc_combat_, *player, time, dt, melee_rng_);
            for (const game::ChangBrothers::Effect& fx : chang_.take_effects()) {
                if (const auto index = particles_ ? particles_->add(fx.name, fx.at) : std::nullopt) {
                    timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No,
                                                             {0, 0, 0}, time + fx.seconds});
                    timed_effects_.back().fixed = {fx.at[0], fx.at[1], fx.at[2]};
                }
            }
            for (const std::string& line : chang_.take_log()) {
                std::cout << "combat: " << line << "\n";
            }
            for (const game::NpcBlow& blow : chang_.take_blows()) {
                resolve_npc_blow(*player, blow);
            }
            lap("npcs: chang");
            // Bach's fight (docs/scripting/bach.md).
            bach_.update(*simulation_, npc_actions_, npc_combat_, *player, time, dt, melee_rng_);
            for (const std::string& line : bach_.take_log()) {
                std::cout << "combat: " << line << "\n";
            }
            for (const game::NpcBlow& blow : bach_.take_blows()) {
                resolve_npc_blow(*player, blow);
            }
            for (const sim::EntityId id : bach_.take_rearmed()) {
                // His new weapon in his hand (none for the holy light).
                if (characters_) {
                    characters_->set_weapon(static_cast<std::int32_t>(id), "");
                }
                npc_actions_.arm(id, "");
                arm_npc(id);
            }
            for (const formats::Vec3& at : bach_.take_bursts()) {
                // The frag grenade's Detonate (0x103ef260): its light over
                // its radius (512), its emitter, a shake over twice it.
                if (combat_effects_) {
                    dynamic_lights_.add({at[0], at[1], at[2]}, 255, 180, 100, 0, game::Bach::kGrenadeLight, 3.0f, 2000.0f,
                                        time, render::kTempEntityLightKey);
                }
                if (const auto index = particles_ ? particles_->add("grenade_frag_emitter", at) : std::nullopt) {
                    timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No,
                                                             {0, 0, 0}, time + 2.0f});
                    timed_effects_.back().fixed = {at[0], at[1], at[2]};
                }
                shake_.start({25.0f, 150.0f, 1.0f, game::Bach::kGrenadeRadius}, at, player->eye(), fight_clock_);
            }
            lap("npcs: bach");
            // Andrei's beast (docs/scripting/andrei.md).
            for (const game::NpcBlow& blow :
                 andrei_.update(*simulation_, npc_actions_, npc_combat_, *player, time, dt, melee_rng_)) {
                resolve_npc_blow(*player, blow);
            }
            for (const game::Andrei::Effect& fx : andrei_.take_effects()) {
                if (const auto index = particles_ ? particles_->add(fx.name, fx.at) : std::nullopt) {
                    timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No,
                                                             {0, 0, 0}, time + fx.seconds});
                    timed_effects_.back().fixed = {fx.at[0], fx.at[1], fx.at[2]};
                }
            }
            for (const std::string& line : andrei_.take_log()) {
                std::cout << "combat: " << line << "\n";
            }
            lap("npcs: andrei");
            // Andrei in hw_609_1 (docs/scripting/andrei_blood.md).
            andrei_blood_.update(
                *simulation_, npc_actions_, *player, time, dt, melee_rng_,
                [this](sim::EntityId id) { return zombie_taken(id); },
                [this](sim::EntityId id) { return in_player_pvs(id); });
            for (const game::AndreiBlood::Effect& fx : andrei_blood_.take_effects()) {
                // A new one removes the last of its kind (StartBloodEmitter,
                // StartSummonEmitter).
                const auto key = std::make_pair(fx.id, fx.summon);
                if (const auto old = andrei_blood_fx_.find(key); old != andrei_blood_fx_.end()) {
                    particles_->remove(old->second.index);
                    andrei_blood_fx_.erase(old);
                }
                // (No bone: his place.)
                if (auto started =
                        start_effect(fx.name, static_cast<std::int32_t>(fx.id), fx.bone, false, {}, -1.0f)) {
                    andrei_blood_fx_.emplace(key, std::move(*started));
                }
            }
            for (const std::string& line : andrei_blood_.take_log()) {
                std::cout << "combat: " << line << "\n";
            }
            lap("npcs: andrei blood");
            // Held by a zombie: the hold's tick, each frame (0x10169960).
            if (player->grabbed_by() != sim::kNoEntity) {
                player->grab_tick(*simulation_, std::exchange(grab_pressed_, false));
            }
            // The zombies (docs/scripting/zombies.md): their own fight, the
            // lunge that ends in the grab, their deaths.
            for (const game::NpcBlow& blow : zombies_.update(*simulation_, npc_actions_, npc_combat_.graph(), *player, time,
                                                             dt, melee_rng_,
                                                             [this](sim::EntityId id) { return zombie_taken(id); })) {
                resolve_npc_blow(*player, blow);
            }
            if (zombies_.fighting_anyone()) {
                simulation_->note_combat();
            }
            for (const sim::EntityId id : zombies_.take_grabs()) {
                zombie_grabs(*player, id);
            }
            for (const sim::EntityId id : zombies_.take_ragdolls()) {
                if (!dying_.contains(id) && !ragdolls_.contains(id)) {
                    dying_[id] = {0.0f, 0.0f, 0.0f};
                }
            }
            for (const std::string& line : zombies_.take_log()) {
                std::cout << "zombie: " << line << "\n";
            }
            lap("npcs: zombies");
            // The ghoul crouchers' madness (docs/scripting/ghoul_crouchers.md).
            crouchers_.update(*simulation_, npc_actions_, time,
                              [this](sim::EntityId id) { return zombie_taken(id); });
            for (const std::string& line : crouchers_.take_log()) {
                std::cout << "croucher: " << line << "\n";
            }
            lap("npcs: crouchers");
            // Ming Xiao's fight (docs/scripting/ming_xiao.md).
            // (Her bones as last drawn, read without waiting for the drawing.)
            ming_xiao_.set_slow_bullets(kSlowBullets[level]);
            for (const game::NpcBlow& blow : ming_xiao_.update(
                     *simulation_, npc_actions_, *player, time, dt, melee_rng_,
                     [this](sim::EntityId id) { return zombie_taken(id); },
                     [this](sim::EntityId id, std::string_view bone) {
                         return characters_
                                    ? characters_.peek()->bone_position(static_cast<std::int32_t>(id), bone)
                                    : std::nullopt;
                     })) {
                if (blow.victim != sim::kNoEntity) {
                    resolve_blow_on_npc(blow); // Her spit on another in its way.
                } else {
                    resolve_npc_blow(*player, blow);
                }
            }
            if (ming_xiao_.fighting_anyone()) {
                simulation_->note_combat();
            }
            for (const game::MingXiao::Effect& fx : ming_xiao_.take_effects()) {
                if (fx.at) { // Where it was put, not following her.
                    if (const auto index = particles_ ? particles_->add(fx.name, *fx.at) : std::nullopt) {
                        timed_effects_.push_back(CharacterEffect{*index, 0, {}, false, CharacterEffect::Screen::No,
                                                                 {0, 0, 0}, time + fx.seconds});
                        timed_effects_.back().fixed = *fx.at;
                    }
                    continue;
                }
                const auto fit = fx.tree             ? CharacterEffect::Fit::BoneOrigin
                                 : !fx.bone.empty() ? CharacterEffect::Fit::Bone
                                                    : CharacterEffect::Fit::Origin;
                // (Her spit's on the player: on their body, or in their view.)
                const std::int32_t on = fx.on == player->id() ? render::CharacterRenderer::kPlayerBody
                                                              : static_cast<std::int32_t>(fx.on);
                if (auto started = start_effect(fx.name, on, fx.tree ? "Bip01" : fx.bone, fx.tree, {},
                                                time + fx.seconds,
                                                fx.screen ? CharacterEffect::Screen::Center : CharacterEffect::Screen::No,
                                                fit)) {
                    timed_effects_.push_back(std::move(*started));
                }
            }
            for (const std::string& line : ming_xiao_.take_log()) {
                std::cout << "ming xiao: " << line << "\n";
            }
            // Her severed tentacles and grubs (docs/scripting/ming_xiao.md#the-severed-tentacle).
            ming_tentacles_.update(*simulation_, npc_actions_, *player, time, dt, melee_rng_,
                                   [this](sim::EntityId id) { return zombie_taken(id); });
            for (const game::MingXiao::Effect& fx : ming_tentacles_.take_effects()) {
                if (const auto index =
                        fx.at && particles_ ? particles_->add(fx.name, *fx.at) : std::nullopt) {
                    timed_effects_.push_back(CharacterEffect{
                        *index, 0, {}, false, CharacterEffect::Screen::No, {0, 0, 0}, time + fx.seconds});
                    timed_effects_.back().fixed = *fx.at;
                }
            }
            for (const std::string& line : ming_tentacles_.take_log()) {
                std::cout << "ming xiao tentacle: " << line << "\n";
            }
            lap("npcs: ming xiao");
            // The rats (docs/scripting/animals.md): they run from the player
            // and from shots.
            rats_.update(
                *simulation_, npc_actions_, *player, time, dt, melee_rng_,
                [this](sim::EntityId id) { return rat_taken(id); }, [this](sim::EntityId id) { return in_player_pvs(id); });
            for (const std::string& line : rats_.take_log()) {
                std::cout << "rat: " << line << "\n";
            }
            lap("npcs: rats");
            // The werewolf (docs/scripting/werewolf.md).
            for (const game::NpcBlow& blow : werewolf_.update(*simulation_, npc_actions_, *player, time, dt, melee_rng_,
                                                              [this](sim::EntityId id) { return zombie_taken(id); })) {
                resolve_npc_blow(*player, blow);
            }
            if (werewolf_.fighting_anyone()) {
                simulation_->note_combat();
            }
            for (const std::string& line : werewolf_.take_log()) {
                std::cout << "werewolf: " << line << "\n";
            }
            // The first Tzimisce creations (docs/scripting/tzimisce.md), and
            // the map's bodies they pick up and throw.
            {
                std::vector<game::Tzimisce::Body> bodies;
                for (const auto& [id, ragdoll] : ragdolls_) {
                    const sim::Entity* e = simulation_->entity(id);
                    if (!e || e->removed() || e->hidden() || e->classname() != "prop_ragdoll") {
                        continue;
                    }
                    game::Tzimisce::Body& b = bodies.emplace_back();
                    b.id = id;
                    b.origin = ragdoll.centre();
                    b.resting = ragdoll.asleep() && !ragdoll.held();
                    for (int i = 0; i < 4; ++i) {
                        b.grab[static_cast<std::size_t>(i)] =
                            ragdoll.bone_origin(game::Tzimisce::kGrabBones[i]);
                    }
                }
                tzimisce_.set_bodies(std::move(bodies));
            }
            for (const game::NpcBlow& blow :
                 tzimisce_.update(*simulation_, npc_actions_, *player, time, dt, melee_rng_,
                                  [this](sim::EntityId id) { return zombie_taken(id); })) {
                resolve_npc_blow(*player, blow);
            }
            for (const game::Tzimisce::BodyEvent& ev : tzimisce_.take_body_events()) {
                const auto r = ragdolls_.find(ev.body);
                if (r == ragdolls_.end()) {
                    continue;
                }
                switch (ev.kind) {
                case game::Tzimisce::BodyEvent::Kind::Throw:
                    r->second.launch(ev.velocity);
                    break;
                case game::Tzimisce::BodyEvent::Kind::Drop:
                    r->second.release();
                    break;
                case game::Tzimisce::BodyEvent::Kind::Remove:
                    ragdolls_.erase(r);
                    simulation_->remove(ev.body);
                    break;
                }
            }
            if (tzimisce_.fighting_anyone()) {
                simulation_->note_combat();
            }
            for (const std::string& line : tzimisce_.take_log()) {
                std::cout << "tzimisce: " << line << "\n";
            }
            // The second creations (docs/scripting/tzimisce.md#the-second-creation),
            // in the melee's places with those fighting the player.
            tzimisce_headclaw_.set_slow_bullets(kSlowBullets[level]);
            for (const game::NpcBlow& blow :
                 tzimisce_headclaw_.update(*simulation_, npc_actions_, *player, time, dt, melee_rng_,
                                           [this](sim::EntityId id) { return zombie_taken(id); })) {
                if (blow.victim != sim::kNoEntity) {
                    resolve_blow_on_npc(blow); // Its bolt on another in its way.
                } else {
                    resolve_npc_blow(*player, blow);
                }
            }
            if (tzimisce_headclaw_.fighting_anyone()) {
                simulation_->note_combat();
            }
            for (const std::string& line : tzimisce_headclaw_.take_log()) {
                std::cout << "headclaw: " << line << "\n";
            }
        }
        lap("npcs: werewolf");
        // The cops (docs/scripting/reactions.md#cops): those fighting the
        // player are its pursuit; those made for a crime are sent to the scene.
        int pursuing = 0, hunting = 0;
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            const sim::Entity* e = simulation_->entity(id);
            if (!e || e->removed() || !npc_combat_.fighting(id)) {
                continue;
            }
            if (formats::iequals(e->classname(), "npc_VCop")) {
                ++pursuing;
            } else if (formats::iequals(e->classname(), "npc_VHunter")) {
                ++hunting;
            }
        }
        simulation_->cops().set_pursuing(*simulation_, pursuing);
        simulation_->cops().set_hunting(*simulation_, hunting);
        for (const sim::CopResponse::Spawned& s : simulation_->cops().take_spawned()) {
            npc_reactions_.send(*simulation_, npc_actions_, s.cop, s.where, time);
        }
        for (const std::string& line : npc_reactions_.take_log()) {
            std::cout << "reaction: " << line << "\n";
        }
        for (const std::string& line : npc_combat_.take_log()) {
            std::cout << "combat: " << line << "\n";
        }
        // An NPC walking up to talk (SCHED_TROIKA_START_PLAYER_DIALOG;
        // docs/formats/dialogue.md#talkers-inputs-and-outputs): by the node
        // graph's way, its relaxed run (FORCE_RELAXED_ANIMS; it walks if it
        // set off within its distance, TASK_WALK_RUN_PATH_FOR_DIALOG), to
        // within the session's reach of where the player stood as it set
        // off (its goal a place, not the player). No way there: the
        // conversation begins where it stands (OpenBL's).
        if (const auto& approach = session_.approach()) {
            if (sim::Entity* e = simulation_->entity(approach->npc)) {
                const formats::Vec3 to = approach->goal;
                const auto there = game::npc_walk_to(*simulation_, npc_actions_, npc_combat_.graph(), *e, approach_walk_,
                                                     to, approach->walk ? "ACT_WALK" : "ACT_RUN_RELAXED", session_.approach_reach(),
                                                     time, dt);
                if (!there) {
                    approach_walk_ = {};
                    session_.end_approach();
                } else if (*there) {
                    // Arrived: the conversation begins (TASK_WALK_RUN_PATH_FOR_DIALOG
                    // done). (The session's own reach test alone came up short
                    // by the walk's half-unit slack, and Jack stood before the
                    // player until the stall gave up on him.)
                    approach_walk_ = {};
                    npc_actions_.stop(*simulation_, approach->npc);
                    session_.end_approach();
                }
            }
        } else if (!approach_walk_.path.empty() || approach_walk_.next) {
            approach_walk_ = {};
        }
        lap("npcs: cops, approach");
        // The NPCs scripted_sequences have (docs/scripting/scripted_sequences.md).
        scripted_.update(*simulation_, npc_actions_, time, dt, [this](sim::EntityId id) { return taken_from_scripts(id); });
        for (const sim::EntityId id : scripted_.take_provoked()) {
            npc_combat_.provoke(*simulation_, id); // An aiscripted_schedule's enemy: the player.
        }
        for (const std::string& line : scripted_.take_log()) {
            std::cout << "script: " << line << "\n";
        }
        lap("npcs: scripted");
        // The choreographed scenes' actors (docs/scripting/choreographed_scenes.md):
        // their sequences, and the gestures layered over them.
        choreo_.update(*simulation_, npc_actions_, time);
        for (const game::ChoreoScenes::GestureStart& g : choreo_.take_gestures()) {
            if (characters_) {
                characters_->play_gesture(static_cast<std::int32_t>(g.actor), g.name, time - g.into, g.duration);
            }
        }
        for (const std::string& line : choreo_.take_log()) {
            std::cout << "scene: " << line << "\n";
        }
        lap("npcs: choreo");
        simulation_->follow_controller(); // The player goes with its controller NPC.
        // The bosses fought, for the HUD's bars.
        // Listed as they enter combat: NpcCombat's fights, and Andrei's blood
        // form, whose fight is his own (game::AndreiBlood).
        boss_bars_.update(*simulation_, time, [this](sim::EntityId id) {
            return npc_combat_.fighting(id) || game::AndreiBlood::fighting(*simulation_, id) ||
                   ming_xiao_.fighting(id);
        });
        lap("npcs: boss bars");
        // Patrols (docs/scripting/patrols.md), for the NPCs nothing else has.
        // Followers (docs/scripting/followers.md): before patrols and
        // places, as the troika's idle looks at its boss first.
        followers_.update(*simulation_, npc_actions_, time, dt, melee_rng_, [this](sim::EntityId id) { return owner(id); });
        for (const std::string& line : followers_.take_log()) {
            std::cout << "follower: " << line << std::endl;
        }
        lap("npcs: followers");
        patrols_.update(*simulation_, npc_actions_, time, dt, [this](sim::EntityId id) { return owner(id); });
        lap("npcs: patrols");
        for (const std::string& line : patrols_.take_log()) {
            std::cout << "patrol: " << line << "\n";
        }
        // Interesting places (docs/scripting/interesting_places.md), for
        // the NPCs nothing else has, a patrol included.
        places_.update(
            *simulation_, npc_actions_, time, dt, melee_rng_, [this](sim::EntityId id) { return owner(id); },
            [this](sim::EntityId id) { return in_player_pvs(id); });
        for (const std::string& line : places_.take_log()) {
            std::cout << "place: " << line << "\n";
        }
        // Armed NPCs' weapons, out or put away (check_weapon), as their
        // state changes (OnStateChange, 0x102ae140). *OpenBL's:* the first
        // look is taken once the player is in the map.
        for (const sim::EntityId id : wielders_) {
            const sim::NpcState state = npc_state(id);
            if (const auto it = weapon_states_.find(id); it == weapon_states_.end() || it->second != state) {
                weapon_states_[id] = state;
                check_weapon(id);
            }
        }
        lap("npcs: places");
        // What NPCs say on their own (docs/scripting/voices.md): idle lines,
        // floats, and their fights' and frights' barks.
        {
            game::NpcVoices::Senses senses;
            senses.owner = [this](sim::EntityId id) { return owner(id); };
            senses.in_pvs = [this](sim::EntityId id) { return in_player_pvs(id); };
            senses.in_sight = [this](sim::EntityId id) {
                const sim::Player* p = simulation_->player();
                const sim::Entity* e = simulation_->entity(id);
                if (!p || !e || !in_player_pvs(id)) {
                    return false;
                }
                const formats::Vec3 at = e->position();
                const sim::Trace t = simulation_->trace(p->eye(), {at[0], at[1], at[2] + 60.0f}, {0, 0, 0}, {0, 0, 0},
                                                        sim::contents::Solid, p->id());
                return t.fraction >= 1.0f;
            };
            senses.player_talking = session_.dialogue() != nullptr;
            senses.insane = [this](sim::EntityId id) {
                const sim::DisciplineHit* h = simulation_->discipline_hits().on(id);
                return h && formats::iequals(h->schedule, "SCHED_TROIKA_D_BERSERK");
            };
            senses.calm = [this](sim::EntityId id) { return discipline_victims_.calm(id); };
            senses.alert = [this](sim::EntityId id) {
                const auto s = npc_reactions_.state(id);
                return s == game::NpcReactions::State::Investigating || s == game::NpcReactions::State::Alert;
            };
            senses.suspicious = [this](sim::EntityId id) {
                return npc_reactions_.state(id) == game::NpcReactions::State::Suspicion;
            };
            senses.comforting = [this](sim::EntityId id) { return comfort_.comforting(id); };
            npc_voices_.update(*simulation_, time, melee_rng_, senses, npc_combat_.take_cues(), npc_reactions_.take_cues(),
                               npc_actions_.take_activity_changes());
            for (const std::string& line : npc_voices_.take_log()) {
                std::cout << "voice: " << line << "\n";
            }
        }
        lap("npcs: voices");
        update_bodies(time);
        lap("npcs: bodies");
        npc_actions_.update(*simulation_, time);
        lap("npcs: actions");
    }

    // The NPC talked to plays its disposition's stances, changing them on
    // the line's pauses and while it waits for the player, and the
    // sequences the line's choreography names
    // (docs/ANIMATION.md#conversation-stances). Back to its idle after.
    void update_conversation(float time) {
        const Conversation& c = conversation_;
        if (c.npc != conversing_) {
            if (conversing_ != sim::kNoEntity && characters_) {
                characters_->end_gesture(static_cast<std::int32_t>(conversing_), time, kGestureCut);
            }
            conversing_ = c.npc;
            conversation_begins_ = true;
            conversed_line_ = 0;
            voice_mark_ = -1.0f;
            if (conversing_ != sim::kNoEntity) {
                stand_still();
            }
            if (conversing_ != sim::kNoEntity && !scripted_.shielded(conversing_)) {
                npc_actions_.stop(*simulation_, conversing_); // Its body shows.
            }
        }
        run_line_python(c);
        if (conversing_ == sim::kNoEntity || !simulation_->entity(conversing_)) {
            return;
        }
        if (scripted_.shielded(conversing_)) {
            return; // A script that cannot be interrupted keeps its body (the Prince at his desk).
        }
        game::ConversationBody& body = bodies_.body(conversing_);
        if (!disposition_params_) {
            disposition_params_ = game::resolve_dispositions(session_.dispositions());
        }
        if (!disposition_params_->empty()) {
            const auto [name, level] = session_.disposition_of(conversing_);
            body.set_disposition((*disposition_params_)[game::find_disposition(*disposition_params_, name, level)],
                                   time);
        }
        if (conversation_begins_) {
            conversation_begins_ = false;
            body.begin(time);
        }
        if (c.line != conversed_line_) {
            // A new line: the last one's gesture gives way (the original
            // drops it at once, RemoveAllGestures; OpenBL fades it).
            conversed_line_ = c.line;
            voice_mark_ = -1.0f;
            line_interrupted_ = false;
            if (characters_) {
                characters_->end_gesture(static_cast<std::int32_t>(conversing_), time, kGestureCut);
            }
        }
        if (c.speaking && c.events) {
            for (const formats::VcdEvent& ev : *c.events) {
                if (ev.start <= voice_mark_ || ev.start > c.voice_time) {
                    continue;
                }
                if (ev.type == "silence") {
                    body.silence(std::strtof(ev.param.c_str(), nullptr), time);
                } else if (ev.type == "sequence") {
                    body.sequence(ev.param, time);
                } else if (ev.type == "bodysound") {
                    // A sound beside the line (Bloodlines' bodysound: the
                    // taxi's horn before Jack's "guess you got a cab to
                    // catch", jack_tutorial line 871), from the speaker.
                    // (Played as a plain sound from it: OpenBL's.)
                    std::string path = ev.param;
                    std::replace(path.begin(), path.end(), '\\', '/');
                    simulation_->play_sound(conversing_, path);
                    std::cout << "body sound " << path << std::endl;
                } else if (ev.type == "gesture" && characters_) {
                    // Over the stance, stretched to the event, from its start.
                    const bool played = characters_->play_gesture(static_cast<std::int32_t>(conversing_), ev.param,
                                                                  time - (c.voice_time - ev.start),
                                                                  std::max(ev.end - ev.start, 0.1f));
                    std::cout << "gesture " << ev.param << " over " << ev.end - ev.start << " s"
                              << (played ? "" : " (the model has none)") << std::endl;
                }
            }
            voice_mark_ = c.voice_time;
        }
        if (c.cut && !line_interrupted_) {
            line_interrupted_ = true;
            body.interrupt(time);
            if (characters_) {
                characters_->end_gesture(static_cast<std::int32_t>(conversing_), time, kGestureCut);
            }
        }
        body.update(time, c.speaking);
        if (body.number() != talk_shown_) {
            talk_shown_ = body.number();
            std::cout << "body " << body.label() << " (stance " << body.stance() + 1 << ")" << std::endl;
        }
    }

    // A line's python events (its .vcd's Scripts channel), each run as the
    // voice reaches it, as the original's scene runs it: jack_tutorial's
    // line 191 calls OnPreRaidSounds() 0.68 s in, the blast Jack breaks off
    // at. A line cut short, or the conversation over, runs the rest at once
    // (OpenBL's: the original's scene stops with its line, losing them).
    void run_line_python(const Conversation& c) {
        const sim::Player* p = simulation_->player();
        const sim::ScriptContext context{c.npc, p ? p->id() : sim::kNoEntity};
        const auto run = [&](float upto) {
            for (const formats::VcdEvent& ev : *python_events_) {
                if (ev.type != "python" || ev.start <= python_mark_ || ev.start > upto) {
                    continue;
                }
                // param2 formatted with param (CSceneEntity::StartEvent,
                // 0x10082ee0); the game's two carry the statement in both.
                std::string statement = ev.param2;
                if (const std::size_t at = statement.find("%s"); at != std::string::npos) {
                    statement.replace(at, 2, ev.param);
                }
                if (!statement.empty()) {
                    std::cout << "line script " << statement << std::endl;
                    simulation_->queue_script(statement, 0.0, context);
                }
            }
            python_mark_ = std::max(python_mark_, upto);
        };
        if (c.events != python_events_) {
            if (python_events_) {
                run(std::numeric_limits<float>::infinity());
            }
            python_events_ = c.events;
            python_mark_ = -1.0f;
        }
        if (python_events_ && c.speaking) {
            run(c.voice_time);
        }
    }

    // A conversation with a payphone is a call (game::PayphoneCall): picked
    // up as it begins, hung up as it ends. The body is posed here, seen in
    // third person as any grapple is (client.dll 0x100a5e8c), with no
    // camera shot (docs/scripting/feeding.md#payphones).
    void update_call() {
        sim::Player* caller = simulation_->player();
        if (!caller) {
            return;
        }
        const game::Dialogue* talk = session_.dialogue();
        const sim::Entity* partner = talk ? simulation_->entity(talk->npc()) : nullptr;
        const bool on_phone = partner && game::payphone_class(partner->classname());
        const float now = frame_time_; // The NPCs' clock: the receiver is played as they are.
        // The weapon put away first (0x10178280 wields item_w_unarmed
        // before the grapple).
        if (on_phone && !payphone_.active() && !moves_model().empty()) {
            put_away();
        }
        if (on_phone && !payphone_.active() && !moves_model().empty() &&
            payphone_.start(*simulation_, npc_actions_, *caller, moves_model(), talk->npc(), now)) {
            std::cout << "payphone: " << partner->targetname() << " picked up" << std::endl;
            call_in_third_person_ = camera_mode_.third_person();
            camera_mode_.set_third_person(true);
        }
        const bool was = payphone_.active();
        call_body_ = std::nullopt;
        if (const auto call = payphone_.update(*simulation_, npc_actions_, on_phone && talk->npc() == payphone_.phone(), now)) {
            call_body_ = *call;
            if (!body_) {
                body_ = render::PlayerBody{};
                body_->model = moves_model();
            }
            body_->feet = caller->feet();
            body_->yaw = payphone_.yaw();
            body_->sequence = call->sequence;
            body_->restart = call->restart;
            body_->move_yaw = 0.0f;
            body_->speed = 0.0f;
            body_->rate = 1.0f;
            body_->alpha = obfuscate_look_.alpha();
            body_cover_ = obfuscate_look_.hidden();
        } else if (was) {
            std::cout << "payphone: hung up" << std::endl;
            camera_mode_.set_third_person(call_in_third_person_);
        }
    }

    // A conversation beginning: the player stops where it stands and the
    // body stands at its idle, rather than running on in place as the view
    // goes to the eyes (OpenBL's; the controls do nothing while talking).
    void stand_still() {
        if (sim::Player* p = simulation_->player()) {
            p->stop();
        }
        if (!body_) {
            return;
        }
        std::string idle = "idle01";
        const std::string item = gun_ready_ ? readied_gun_ : fists_ ? wielded_ : std::string("item_w_unarmed");
        if (body_activities_model_ == moves_model() && !moves_model().empty()) {
            const std::string chosen = game::first_present(game::player_weapon_activities(item, "ACT_IDLE"), body_activities_);
            if (!chosen.empty() && !formats::iequals(chosen, "ACT_IDLE")) {
                idle = chosen;
            }
        }
        body_->sequence = idle;
        body_->move_yaw = 0.0f;
        body_->speed = 0.0f;
    }

    // Whether NPC `id` stands in the player's potentially visible set (all
    // of the map, where it has no visibility data).
    bool in_player_pvs(sim::EntityId id) {
        const formats::BspFile& bsp = simulation_->bsp();
        const sim::Player* p = simulation_->player();
        const sim::Entity* e = simulation_->entity(id);
        if (!p || !e || bsp.visibility.clusters <= 0 || bsp.leafs.empty()) {
            return true;
        }
        const auto eye = p->eye();
        const std::int32_t mine = bsp.leafs[bsp.leaf_at({eye[0], eye[1], eye[2]})].cluster;
        if (mine < 0) {
            return true;
        }
        if (mine != pvs_cluster_) {
            pvs_cluster_ = mine;
            pvs_bits_ = bsp.visibility.decompress(mine);
        }
        const formats::Vec3 at = e->position();
        const std::int32_t its = bsp.leafs[bsp.leaf_at({at[0], at[1], at[2] + 36.0f})].cluster;
        return its >= 0 && static_cast<std::size_t>(its >> 3) < pvs_bits_.size() &&
               ((pvs_bits_[static_cast<std::size_t>(its >> 3)] >> (its & 7)) & 1) != 0;
    }

    // Which system has an NPC now (game::NpcOwner).
    // In a conversation with the player, or walking up to start one.
    bool talking(sim::EntityId id) {
        const game::Dialogue* talk = session_.dialogue();
        const auto& approach = session_.approach();
        return (talk && talk->npc() == id) || (approach && approach->npc == id);
    }

    game::NpcOwner owner(sim::EntityId id) {
        game::NpcFacts f;
        const sim::Entity* e = simulation_->entity(id);
        f.gone = !e || e->removed() || e->hidden() || !sim::npc_character_class(e->classname());
        if (!f.gone) {
            const sim::Character* c = simulation_->character(id);
            const sim::Player* p = simulation_->player();
            // (One playing its death at an interesting place is dead to all
            // else: SCHED_TROIKA_DO_INTERESTING_PLACE_DEATH has no interrupts.)
            f.dead = (c && sim::dead(*c)) || dying_.count(id) != 0 || ragdolls_.count(id) != 0 || places_.dying(id);
            // (DisableThink holds it too: nothing has it, and it keeps what it plays.)
            f.held = discipline_victims_.held(id) || feed_animation_.victim() == id || stealth_kill_.victim() == id ||
                     (p && p->feeding() == id) || e->think_disabled() || npc_fires_.burning(id);
            f.talking = talking(id);
            f.fighting = npc_combat_.fighting(id) || zombies_.driving(id) || werewolf_.driving(id) ||
                         tzimisce_.driving(id) || tzimisce_headclaw_.driving(id) || andrei_blood_.busy(id) ||
                         crouchers_.driving(id) || ming_xiao_.driving(id) || ming_tentacles_.driving(id);
            // (What an NPC plays at its interesting place is no reaction.)
            f.visiting = places_.driving(id);
            f.reacting = npc_reactions_.handling(id) || rats_.driving(id) || (npc_actions_.reacting(id) && !f.visiting) ||
                         comfort_.comforting(id);
            f.patrolling = patrols_.driving(id);
            f.following = followers_.driving(id);
            f.scripted = scripted_.possessed(id) || choreo_.held(id); // (A scene's actor too.)
        }
        return game::npc_owner(f);
    }

    // Something outranks a zombie's own doings: a script, a scene, a hold,
    // a conversation, the grab's embrace.
    bool zombie_taken(sim::EntityId id) {
        const sim::Player* p = simulation_->player();
        return scripted_.possessed(id) || choreo_.held(id) || talking(id) || discipline_victims_.held(id) ||
               feed_animation_.victim() == id || stealth_kill_.victim() == id || (p && p->feeding() == id);
    }
    // Something outranks a rat's own doings: as a zombie's, and a reaction
    // under way (a crime it flees, the troika's).
    bool rat_taken(sim::EntityId id) { return zombie_taken(id) || npc_reactions_.handling(id); }
    // A zombie's lunge has ended (TASK_VZOMBIE_ATTEMPT_FEED): it has the
    // player grab it, if they can (BeFedOnByZombie). Held, the player is
    // seen from behind, weapon away, until the release has played out.
    void zombie_grabs(sim::Player& player, sim::EntityId id) {
        if (feed_animation_.active() || stealth_kill_.active() || session_.dialogue() || knockdown_ ||
            !player.begin_zombie_grab(*simulation_, id)) {
            return;
        }
        const std::string body = !body_model_.empty() || !player.character() || !simulation_->rules()
                                     ? body_model_
                                     : game::player_body_model(*simulation_->rules(), *player.character(),
                                                               player.character()->armor_index());
        if (!feed_animation_.start_zombie(*simulation_, npc_actions_, player, body, id, fight_clock_)) {
            player.end_zombie_grab(); // No embrace in the models.
            return;
        }
        fighter_.stop();
        gun_ready_ = false;
        if (!grab_view_held_) {
            grabbed_in_third_person_ = camera_mode_.third_person();
        }
        grab_view_held_ = true;
        camera_mode_.set_third_person(true);
        const sim::Entity* e = simulation_->entity(id);
        std::cout << "zombie: " << (e && !e->targetname().empty() ? std::string(e->targetname()) : std::string("a zombie"))
                  << " grabs you\n";
    }
    // Something a scripted_sequence gives way to has the NPC (unless the
    // script cannot be interrupted): a fight, a flight, a hold.
    bool taken_from_scripts(sim::EntityId id) {
        const sim::Player* p = simulation_->player();
        const auto reaction = npc_reactions_.state(id);
        return npc_combat_.fighting(id) || reaction == game::NpcReactions::State::Fleeing ||
               reaction == game::NpcReactions::State::Cowering || talking(id) ||
               discipline_victims_.held(id) || feed_animation_.victim() == id || stealth_kill_.victim() == id ||
               (p && p->feeding() == id) || npc_fires_.burning(id);
    }
    // What its SCHED_TROIKA_ONFIRE gives way to (the original's forced
    // schedule refuses an NPC a script holds, 0x102ae780; OpenBL's: also one
    // talking, held by a power, fed on or in a scene, each driven elsewhere).
    bool fire_cannot_take(sim::EntityId id) {
        const sim::Player* p = simulation_->player();
        return scripted_.shielded(id) || choreo_.held(id) || talking(id) || discipline_victims_.held(id) ||
               feed_animation_.victim() == id || stealth_kill_.victim() == id || (p && p->feeding() == id);
    }

    // The idle NPCs in their dispositions' stances, and those of them that
    // look around (docs/ANIMATION.md#stances-outside-conversations).
    void update_bodies(float time) {
        // The NPCs that may: found as the map makes them.
        for (; stance_npcs_counted_ < simulation_->entity_count(); ++stance_npcs_counted_) {
            const auto id = static_cast<sim::EntityId>(stance_npcs_counted_);
            const sim::Entity* e = simulation_->entity(id);
            if (e && game::disposition_idle_class(e->classname()) && e->number("use_interesting") == 0) {
                stance_npcs_.push_back(id);
            }
        }
        if (!disposition_params_) {
            disposition_params_ = game::resolve_dispositions(session_.dispositions());
        }
        std::vector<game::NpcBodies::Idle> idle;
        if (!disposition_params_->empty()) {
            for (const sim::EntityId id : stance_npcs_) {
                if (owner(id) != game::NpcOwner::Idle) {
                    continue;
                }
                const auto [name, level] = session_.disposition_of(id);
                const game::DispositionParams& d =
                    (*disposition_params_)[game::find_disposition(*disposition_params_, name, level)];
                if (!bodies_.has_stances(id, d.animation)) {
                    continue; // Its model has none: the renderer's idle.
                }
                // An idle loop a reaction or a fight left on it gives way.
                if (const game::NpcActions::Playing* p = npc_actions_.playing(id);
                    p && formats::iequals(p->activity, "ACT_IDLE")) {
                    npc_actions_.stop(*simulation_, id);
                }
                const sim::Entity* e = simulation_->entity(id);
                const auto* npc = dynamic_cast<const sim::Npc*>(e);
                idle.push_back({id, &d, e->number("allow_alert_lookaround") != 0 && !(npc && npc->patrol()),
                                npc_combat_.enemy_sightings(id)});
            }
        }
        // An armed NPC with nothing else to do stands as its weapon has it
        // (ACT_IDLE_KNIFE), unless its disposition's stances show.
        for (const sim::EntityId id : armed_npcs_) {
            if (owner(id) != game::NpcOwner::Idle || npc_actions_.busy(id) ||
                std::any_of(idle.begin(), idle.end(), [&](const game::NpcBodies::Idle& i) { return i.id == id; })) {
                continue;
            }
            if (const std::string held = npc_actions_.weapon_activity(*simulation_, id, "ACT_IDLE"); !held.empty()) {
                npc_actions_.loop(*simulation_, id, "ACT_IDLE", time);
            }
        }
        const auto looking = bodies_.update(
            time, idle, [this](sim::EntityId id) { return characters_ && characters_->in_view(static_cast<std::int32_t>(id)); },
            melee_rng_);
        for (const sim::EntityId id : looking) {
            npc_reactions_.look_around(*simulation_, npc_actions_, id, time, melee_rng_);
        }
        if (conversing_ != sim::kNoEntity) {
            bodies_.keep(conversing_);
        }
        if (const std::uint64_t signature = bodies_.signature(); signature != bodies_signature_) {
            bodies_signature_ = signature;
            simulation_->touch(); // What the NPCs show changed.
        }
    }
    game::NpcCombat npc_combat_{gfs_};
    game::NpcReactions npc_reactions_;
    game::NpcPatrols patrols_;
    game::NpcPlaces places_{gfs_};
    game::Followers followers_;
    game::NpcVoices npc_voices_;
    std::int32_t pvs_cluster_ = -2;      // The player's cluster the bits below are of.
    std::vector<std::uint8_t> pvs_bits_; // Its potentially visible set, a bit a cluster.
    game::ScriptedSequences scripted_;
    game::ChoreoScenes choreo_;
    game::ChangBrothers chang_;
    game::Bach bach_; // Bach's fight (docs/scripting/bach.md).
    game::Andrei andrei_{gfs_};
    // Andrei in hw_609_1 (docs/scripting/andrei_blood.md), and his emitters
    // by his id and kind (the summon's, or the vanishing's and coming back's).
    game::AndreiBlood andrei_blood_{gfs_};
    std::map<std::pair<sim::EntityId, bool>, CharacterEffect> andrei_blood_fx_;
    // The zombies (docs/scripting/zombies.md), and the view while one holds
    // the player: third person, as any grapple is seen.
    game::Zombies zombies_{gfs_};
    game::GhoulCrouchers crouchers_;
    game::MingXiao ming_xiao_{gfs_};
    game::MingXiaoTentacle ming_tentacles_{gfs_}; // Her severed tentacles and grubs.
    game::Rats rats_{gfs_};
    game::Werewolf werewolf_{gfs_};
    game::Tzimisce tzimisce_{gfs_};
    game::TzimisceHeadClaw tzimisce_headclaw_{gfs_};
    // The second creation's bolts in flight: their trails; and its slow on
    // the player: its particles (the spine's, the screen's) by creature.
    std::map<std::uint32_t, std::size_t> bolt_trails_;
    std::map<std::uint32_t, std::size_t> spit_trails_; // Ming Xiao's spits' trails, by number.
    // Projectiles' models drawn: by model, the prop renderer's numbers for
    // them (below -1, so no entity's); the next number to give.
    std::map<std::string, std::vector<std::int32_t>> projectile_models_;
    std::set<std::string> unloadable_projectiles_;
    std::int32_t next_projectile_model_ = -2;
    // Broken func_breakables' pieces in flight (update_character_effects),
    // and the prop renderer's numbers for each model and body drawn.
    game::BreakShards break_shards_{4321};
    float break_clock_ = -1.0f;
    std::map<std::pair<std::string, int>, std::vector<std::int32_t>> piece_models_;
    std::map<sim::EntityId, std::vector<std::size_t>> slow_effects_;
    bool grab_view_held_ = false, grabbed_in_third_person_ = false;
    bool grab_pressed_ = false; // A key that shortens the hold, newly pressed since the hold's last tick.
    // The player's powers aimed at others (docs/scripting/disciplines.md#powers-aimed-at-others):
    // their victims, the power shown and whom it is aimed at (its highlight),
    // and a cast made this frame whose caster's effects are to play.
    game::DisciplineVictims discipline_victims_;
    game::NpcFires npc_fires_; // NPCs on fire, in their SCHED_TROIKA_ONFIRE.
    game::NpcComfort comfort_; // NPCs comforting the victims of comfort hits.
    // The summoned creatures' bodies (game::CopyProps, draw_copy_props):
    // characters numbered from kCopyProps down, each showing one copy (its
    // key, 0 none) and kept for the next copy of its model; the colour its
    // overlay was last given.
    static constexpr std::int32_t kCopyProps = -1000;
    struct CopyBody {
        std::int32_t id = 0;
        std::string model;
        std::uint32_t key = 0;
        sim::EntityId victim = sim::kNoEntity;
        std::array<float, 3> colour{255, 255, 255};
    };
    std::vector<CopyBody> copy_bodies_;
    // The projectiles' models (draw_flight_models), numbered from
    // kFlightModels down: each showing one flight (its serial, 0 none).
    static constexpr std::int32_t kFlightModels = -2000;
    struct FlightBody {
        std::int32_t id = 0;
        std::string model;
        std::uint32_t serial = 0;
    };
    std::vector<FlightBody> flight_bodies_;
    // The fires NPCs caught (World::take_ignitions): each one's particle
    // and when it ends by itself, to put out early (World::take_fires_out).
    std::map<sim::EntityId, std::vector<std::pair<std::size_t, float>>> fire_effects_;
    const formats::DisciplineTarget* aim_power_ = nullptr;
    sim::EntityId aim_target_ = sim::kNoEntity;
    const formats::DisciplineTarget* cast_fx_ = nullptr;
    // Feeding (F held): the paired animation, and the view before it.
    game::FeedAnimation feed_animation_{npc_actions_};
    // A call on a payphone (docs/scripting/feeding.md#payphones): the grapple,
    // what the body plays for it (set as the world is drawn, the
    // conversation stopping the walk), and the view held in third person.
    game::PayphoneCall payphone_{npc_actions_};
    std::optional<game::PayphoneCall::Body> call_body_;
    bool call_in_third_person_ = false;
    // A stealth kill under way (docs/scripting/stealth_kills.md), and the NPC
    // the player could kill now (the HUD's stealth_succeed icon).
    game::StealthKillAnimation stealth_kill_{npc_actions_};
    sim::EntityId stealth_target_ = sim::kNoEntity;
    bool stealth_view_held_ = false, stealth_in_third_person_ = false;
    bool lockpick_view_held_ = false, lockpick_in_third_person_ = false;
    bool view_model_at_view_ = false; // The view model is drawn at the view (the lockpick's), not the eyes.
    bool shot_view_model_ = true;     // The camera shot lets it be drawn (set_shot_view_model).
    // The war form: the view held in third person, the last change whose
    // burst was shown, and the model the body is shown with (the beast's in
    // it), whose moves and stances it has.
    bool wolf_view_held_ = false, wolf_in_third_person_ = false;
    double wolf_morph_seen_ = -1;
    // The bosses changing shape now, each with its double.
    std::map<sim::EntityId, sim::EntityId> shape_changes_;
    std::map<sim::EntityId, float> throb_started_; // Blood Boil's victims throbbing, since when.
    std::string shape_model_;
    const std::string& moves_model() const { return shape_model_.empty() ? body_model_ : shape_model_; }
    std::string pace_item_; // The item the player's pace activities were last given for.
    bool vomit_view_held_ = false, vomit_in_third_person_ = false; // The view held while vomiting, and as it was.
    bool plant_view_held_ = false, plant_in_third_person_ = false; // The same while planting a bomb, or dancing.
    // The dance the body plays on a dance floor: the floor and model it was
    // picked for, and the pick's generator.
    sim::EntityId dance_floor_shown_ = sim::kNoEntity;
    std::string dance_model_, dance_sequence_;
    std::uint32_t dance_seed_ = std::random_device{}();
    // What the physics hand put away as it took hold of something, to be
    // drawn again as it lets go.
    std::optional<std::pair<int, std::string>> carry_put_away_;
    std::string stealth_shot_; // The camera shot this kill plays (one of stealth_kill.txt's at random).
    bool fed_in_third_person_ = false;
    float feed_started_ = 0, feed_yaw_ = 0; // When the embrace began, and the view's yaw then.
    bool feed_refused_ = false; // A feed tried while F is down was refused: not again before a new press.
    bool seduced_ = false;      // The embrace is the seductive one: the seduction camera.
    game::NpcWalk approach_walk_; // The way of the NPC walking up to talk.
    float feed_blend_ = 0;        // The feeding camera's share of the view (eased in and out).
    bool feed_view_held_ = false; // Third person forced for it; restored once it has eased out.
    std::optional<float> died_at_; // The player died then (the fight clock).
    formats::Vec3 death_eye_{};
    float death_yaw_ = 0, death_blend_ = 0;
    formats::Vec3 feed_eye_{};
    std::size_t items_drawn_ = 0; // Entities looked at for item models.
    bool guarding_ = false;          // TAB held, fists readied.
    // Thrown by a flying knockback, until it lands.
    struct Knockdown {
        float started = 0;
        std::uint32_t number = 0; // Restarts the body's sequence.
        const game::MeleeAttack *into = nullptr, *idle = nullptr, *land = nullptr;
        float yaw = 0; // Its facing, square to the blow.
    };
    std::optional<Knockdown> knockdown_;
    std::uint32_t knockdown_number_ = 0x80000000u;
    std::uint32_t noticed_ = 0;      // The attack whose targets were warned.
    // Rolls made as an attack began, by NPC: the attack and the roll.
    std::map<sim::EntityId, std::pair<std::uint32_t, sim::MeleeRoll>> aimed_;

    // As the player's swing begins: each NPC in front within reach that can
    // dodge or block is rolled for, and dodges or blocks now if the roll
    // says so (the original's MeleeRollAndSendNotice).
    void warn_npcs(sim::Player& player) {
        const sim::Character* me = player.character();
        if (!me) {
            return;
        }
        const formats::Vec3 at = player.feet();
        const float yaw = attack_yaw_ / 57.29577951308232f;
        for (sim::EntityId id = 0; id < simulation_->entity_count(); ++id) {
            const sim::Entity* e = simulation_->entity(id);
            if (!e || e->hidden() || e->removed() || !sim::npc_character_class(e->classname())) {
                continue;
            }
            const formats::Vec3 o = e->position();
            const float dx = o[0] - at[0], dy = o[1] - at[1];
            const float distance = std::hypot(dx, dy);
            if (distance > 100.0f || dx * std::cos(yaw) + dy * std::sin(yaw) < 0.5f * distance ||
                !simulation_->can_block(id, at)) {
                continue;
            }
            sim::Character* victim = simulation_->character(id);
            const sim::MeleeRoll roll = sim::roll_melee(*me, *victim, melee_weapon_, melee_rng_);
            aimed_[id] = {noticed_, roll};
            const sim::DefenderReaction reaction = sim::defender_reaction(me->rules().health, roll.margin());
            if (sim::avoids(reaction) && !discipline_victims_.doomed(id)) {
                const auto item = me->rules().item_defs.find(e->value("additionalequipment"));
                const std::string weapon = item != me->rules().item_defs.end() ? item->second.anim_prefix : std::string();
                const float raw = static_cast<float>(me->trait(melee_weapon_.feat).value_or(0));
                npc_combat_.provoke(*simulation_, id);
                // A dodge or a block is the fighter's own (its notice: the
                // dodge now or at its next choice, the guard at its next).
                // (The swing's end on the world's clock as on the
                // player's: off under Celerity.)
                const game::MeleeAttack* swing = fighter_.current();
                const float swing_end =
                    fight_clock_ + (swing ? fighter_.started() + swing->duration / fighter_.rate() - player_clock_ : 0.0f);
                const bool dodge =
                    reaction == sim::DefenderReaction::Dodge || reaction == sim::DefenderReaction::DodgeAttack;
                if (dodge && npc_combat_.warn_dodge(*simulation_, npc_actions_, id, at, swing, swing_end,
                                                    reaction == sim::DefenderReaction::DodgeAttack, fight_clock_)) {
                    continue;
                }
                const float swing_start = fight_clock_ - (swing ? player_clock_ - fighter_.started() : 0.0f);
                if (!dodge && npc_combat_.warn_block(*simulation_, id, at, swing, swing_start, swing_end, fight_clock_)) {
                    continue;
                }
                npc_combat_.interrupt(id);
                npc_actions_.react(*simulation_, id, at, reaction, nullptr, weapon, false, raw, fight_clock_, melee_rng_);
            }
        }
    }

    // Where an NPC's melee blow reaches the player, for its impact
    // (docs/scripting/damage.md#impact-effects): on the body model's
    // $surfaceprop, following the bone of its first hitbox. OpenBL's: the
    // point, the side of the player's box facing the attacker at its middle
    // height (the original's melee trace was not read).
    ImpactHit player_blow_hit(const sim::Player& player, const formats::Vec3& from) {
        const formats::Vec3 f = player.feet(), lo = player.mins(), hi = player.maxs();
        float dx = from[0] - f[0], dy = from[1] - f[1];
        const float length = std::hypot(dx, dy);
        if (length < 0.001f) {
            dx = 1.0f;
            dy = 0.0f;
        } else {
            dx /= length;
            dy /= length;
        }
        const float half = (hi[0] - lo[0]) * 0.5f;
        const formats::Vec3 point{f[0] + dx * half, f[1] + dy * half, f[2] + (lo[2] + hi[2]) * 0.5f};
        return character_hit(player.id(), render::CharacterRenderer::kPlayerBody, body_model_, point, {dx, dy, 0.0f});
    }

    // An NPC's blow landing on the player: the same dice the other way
    // round. Guarding and facing it, the player may block or dodge (and the
    // NPC recoils); else the damage, and a knockback by the side struck.
    // A blow one NPC lands on another (a follower's fight,
    // docs/scripting/followers.md#their-relationships): the same dice as on
    // the player, the victim's sheet defending. A blow it may dodge or block
    // with the weapon it holds (the attacker recoiling); a shot it may not.
    // Struck, it is knocked back, turns on the attacker (or flees, unarmed),
    // and dies the attacker's kill, not the player's.
    void resolve_blow_on_npc(const game::NpcBlow& blow) {
        const sim::Entity* e = simulation_->entity(blow.attacker);
        const sim::Entity* v = simulation_->entity(blow.victim);
        const sim::Character* attacker = simulation_->character(blow.attacker);
        sim::Character* victim = simulation_->character(blow.victim);
        const sim::MeleeWeapon* weapon = npc_combat_.weapon(blow.attacker);
        if (!weapon && e && sim::tzimisce_headclaw_class(e->classname())) {
            weapon = tzimisce_headclaw_.weapon(blow.attacker); // Its head's, for a bolt.
        }
        const bool ming = e && sim::ming_xiao_class(e->classname());
        if (!weapon && ming && !blow.attack) {
            weapon = ming_xiao_.spit_weapon(); // Her spit's.
        }
        if (!e || !v || !attacker || !victim || !weapon || sim::dead(*victim) || blow.blast) {
            return;
        }
        simulation_->note_combat();
        const auto name = [](const sim::Entity& x) { return x.targetname().empty() ? x.classname() : x.targetname(); };
        const std::string item(sim::tzimisce_headclaw_class(e->classname()) ? tzimisce_headclaw_.head_item()
                               : ming                                        ? ming_xiao_.spit_item()
                                                                             : e->value("additionalequipment"));
        const formats::Vec3 from = e->position(), at = v->position();
        const bool creation = sim::tzimisce_creation_class(v->classname()); // (As the player's blows.)
        const bool zombie = sim::zombie_class(v->classname()) || sim::werewolf_class(v->classname()) ||
                            creation || sim::ming_xiao_class(v->classname());
        const float raw_attack = static_cast<float>(attacker->trait(weapon->feat).value_or(0));
        const sim::NpcHull hull = sim::npc_hull(*v);
        const formats::Vec3 lo{at[0] + hull.mins[0], at[1] + hull.mins[1], at[2] + hull.mins[2]};
        const formats::Vec3 hi{at[0] + hull.maxs[0], at[1] + hull.maxs[1], at[2] + hull.maxs[2]};
        sim::MeleeRoll roll = sim::roll_melee(*attacker, *victim, *weapon, melee_rng_);
        std::cout << name(*e) << (blow.attack ? " hits " : " shoots ") << name(*v);
        formats::Vec3 point{at[0], at[1], at[2] + 48.0f};
        ImpactHit hit;
        if (blow.shot) {
            // Where its line enters the hull; no dodging a shot.
            roll.defense = 0;
            const auto& [s0, s1] = *blow.shot;
            const formats::Vec3 d = unit({s1[0] - s0[0], s1[1] - s0[1], s1[2] - s0[2]});
            float t0 = 0, t1 = 1e9f;
            for (int k = 0; k < 3; ++k) {
                if (std::abs(d[k]) < 1e-6f) {
                    continue;
                }
                float a = (lo[k] - s0[k]) / d[k], b = (hi[k] - s0[k]) / d[k];
                if (a > b) {
                    std::swap(a, b);
                }
                t0 = std::max(t0, a);
                t1 = std::min(t1, b);
            }
            if (t0 <= t1) {
                point = {s0[0] + d[0] * t0, s0[1] + d[1] * t0, s0[2] + d[2] * t0};
            }
            hit = character_hit(blow.victim, static_cast<std::int32_t>(blow.victim), std::string(v->value("model")), point,
                                {-d[0], -d[1], -d[2]});
        } else {
            // The side of its hull that faces the attacker, chest high.
            const formats::Vec3 toward = unit({from[0] - at[0], from[1] - at[1], 0.0f});
            point = {at[0] + toward[0] * hull.maxs[0], at[1] + toward[1] * hull.maxs[1], at[2] + 48.0f};
            hit = character_hit(blow.victim, static_cast<std::int32_t>(blow.victim), std::string(v->value("model")), point,
                                box_face_normal(point, lo, hi));
        }
        // A shot (docs/scripting/melee.md#a-shots-damage): the share of the
        // volley's pellets through its hull.
        std::optional<sim::RangedHit> shot_hit;
        if (blow.shot) {
            const float multiplier = blow.share * static_cast<float>(1 + blow.pellets.size());
            shot_hit = sim::ranged_damage(*attacker, *victim, *weapon, multiplier, melee_rng_);
            std::cout << ": lethality " << shot_hit->lethality << " - soak " << shot_hit->soak << " - defence "
                      << shot_hit->defense << " = " << shot_hit->through;
        } else {
            std::cout << ": attack " << roll.attack << " - defence " << roll.defense << " - soak " << roll.soak << " = "
                      << roll.margin();
        }
        const std::array<std::vector<std::string>, 4>* reactions = blow.hit ? &blow.hit->reactions : nullptr;
        if (blow.attack && !zombie) {
            const sim::DefenderReaction reaction = sim::defender_reaction(victim->rules().health, roll.margin());
            if (sim::avoids(reaction) && simulation_->can_block(blow.victim, from) &&
                !discipline_victims_.doomed(blow.victim)) {
                const auto def = victim->rules().item_defs.find(std::string(v->value("additionalequipment")));
                const std::string held = def != victim->rules().item_defs.end() ? def->second.anim_prefix : std::string();
                const std::string played = npc_actions_.react(*simulation_, blow.victim, from, reaction, reactions, held,
                                                              false, raw_attack, fight_clock_, melee_rng_);
                static constexpr const char* kReactions[] = {"dodges and counters", "dodges", "blocks",
                                                             "blocks, staggered", "is hit"};
                std::cout << ", " << kReactions[static_cast<int>(reaction)] << (played.empty() ? "" : " (" + played + ")");
                if (sim::attacker_reaction(victim->rules().health, roll.margin()) != sim::AttackerReaction::Hit) {
                    npc_combat_.recoil(*simulation_, npc_actions_, blow.attacker, fight_clock_);
                    std::cout << "; it recoils";
                }
                std::cout << "\n";
                show_impact(hit, item, sim::ImpactOutcome::Soak);
                npc_combat_.provoke(*simulation_, blow.victim, blow.attacker);
                return;
            }
        }
        const float points = shot_hit ? shot_hit->damage : sim::melee_damage(*victim, roll, weapon->damage);
        // (Dice; a blow's or a shot's through the hull: hit group 0.)
        const bool bleeds = !blow.shot && bleeding_size(blow.victim) > 0.0f;
        const bool killed = simulation_->hurt_npc(blow.victim, points, weapon->damage.bits, blow.attacker,
                                                  {true, !blow.shot, 0, point});
        if (killed && bleeds && points >= 1.0f) {
            blood_on(blow.attacker, blow.victim, BloodOn::Blow,
                     item.empty() || item.find("fists") != std::string::npos || item.find("claws") != std::string::npos);
        }
        show_impact(hit, item,
                    points <= 0 ? sim::ImpactOutcome::Soak : blow.attack ? sim::ImpactOutcome::Crit : sim::ImpactOutcome::Norm);
        if (blow.shot) {
            body_mark(hit, static_cast<std::int32_t>(blow.victim), item, points <= 0);
        }
        if (points >= 1.0f) {
            bleed(hit.point, unit({at[0] - from[0], at[1] - from[1], 0.0f}),
                  blow.shot ? gun_bleed_bits(item) : weapon->damage.bits,
                  static_cast<float>(shot_hit ? shot_hit->lethality : weapon->damage.dice), blow.victim);
        }
        if (!killed) {
            npc_combat_.provoke(*simulation_, blow.victim, blow.attacker);
            zombies_.provoke(blow.victim);
            tzimisce_.provoke(blow.victim);
            if (!zombie && !sim::tzimisce_headclaw_class(v->classname()) &&
                !npc_combat_.armed(*simulation_, blow.victim)) {
                npc_reactions_.struck(*simulation_, npc_actions_, blow.victim, fight_clock_);
            }
        }
        // A shot knocks it back only as near as the gun's knockback
        // distances (0x1029fbe0, from the shot's source to its middle), and
        // never one whose template has Disallow_Knockbacks; a blow, always.
        sim::ShotKnockback knockback = sim::ShotKnockback::Small;
        std::array<std::vector<std::string>, 4> kinds;
        if (blow.shot) {
            knockback = sim::ShotKnockback::None;
            const auto def = simulation_->rules()->item_defs.find(item);
            if (victim->knockbacks && def != simulation_->rules()->item_defs.end() && !def->second.activations.empty()) {
                const formats::Vec3& s0 = (*blow.shot)[0];
                const float far = std::hypot(at[0] + (hull.mins[0] + hull.maxs[0]) * 0.5f - s0[0],
                                             at[1] + (hull.mins[1] + hull.maxs[1]) * 0.5f - s0[1],
                                             at[2] + (hull.mins[2] + hull.maxs[2]) * 0.5f - s0[2]);
                // The player's gun in its fire mode; an NPC's, its Primary.
                const bool players = simulation_->player() && blow.attacker == simulation_->player()->id() &&
                                     gun_ready_ && formats::iequals(item, readied_gun_);
                knockback = (players ? gun_knockback_
                                     : sim::KnockbackDistances::from_activation(
                                           def->second.activations[def->second.primary()]))
                                .at(far);
            }
            if (knockback != sim::ShotKnockback::None) {
                static constexpr const char* kSides[] = {"BACK", "LEFT", "FORWARD", "RIGHT"};
                for (std::size_t s = 0; s < kinds.size(); ++s) {
                    kinds[s] = {std::string(sim::knockback_activity(knockback)) + kSides[s]};
                }
                reactions = &kinds;
            }
        }
        const bool knocked = knockback != sim::ShotKnockback::None || killed;
        if (knocked) {
            npc_combat_.interrupt(blow.victim);
        }
        const std::string played =
            zombie || !knocked
                ? std::string()
                : npc_actions_.react(*simulation_, blow.victim, from, sim::DefenderReaction::Hit, reactions, {}, killed,
                                     blow.shot && knockback != sim::ShotKnockback::Flying ? 0.0f : raw_attack,
                                     fight_clock_, melee_rng_);
        if (killed && characters_ && simulation_->entity(blow.victim)->number("cantdropweapons") == 0) {
            characters_->set_weapon(static_cast<std::int32_t>(blow.victim), {}); // Dropped.
        }
        if (killed && !sim::werewolf_class(v->classname()) &&
            (!zombie || creation || game::Zombies::ragdolls(*simulation_->entity(blow.victim)))) {
            float dx = at[0] - from[0], dy = at[1] - from[1];
            const float d = std::max(std::hypot(dx, dy), 1.0f);
            dx /= d;
            dy /= d;
            const bool flying = played.find("flying") != std::string::npos;
            const float t = raw_attack * 0.1f;
            const float out = flying ? 220.0f + 180.0f * t : 120.0f, up = flying ? 200.0f + 110.0f * t : 40.0f;
            dying_[blow.victim] = {dx * out, dy * out, up};
        }
        std::cout << ", " << static_cast<int>(points) << " damage, " << sim::hit_points(*victim) << " of "
                  << victim->current("Max_Health") << " left" << (killed ? ": dead" : "")
                  << (played.empty() ? "" : " (" + played + ")") << "\n";
    }
    // A bullet's hole where a shot met a surface (docs/scripting/damage.md#impact-effects):
    // only the bullet impact group leaves one, by the surface's own material,
    // on the world and on brush entities (riding on those that move, gone
    // with a breakable; a breakable's glass takes its break marks), and on
    // props, by their $surfaceprop's material (riding on them).
    // A bullet's mark on a character's body (docs/scripting/damage.md#impact-effects):
    // the decal for its surface's material on its model (flesh: blood1 to
    // 5, soak1 to 5 when soaked), riding on its bones; only the bullet
    // impact group leaves one.
    void body_mark(const ImpactHit& hit, std::int32_t body, std::string_view item, bool soaked) {
        if (!characters_ || sim::impact_group(*simulation_, std::string(item)) != "bullet") {
            return;
        }
        characters_->add_decal(body, sim::bullet_decal(hit.material ? hit.material : 'F', soaked, melee_rng_), hit.point);
    }
    void bullet_hole(const sim::Trace& t, const std::string& item) {
        if (!world_ || t.fraction >= 1.0f || sim::impact_group(*simulation_, item) != "bullet") {
            return;
        }
        const sim::Entity* e = t.entity > 0 ? simulation_->entity(static_cast<sim::EntityId>(t.entity)) : nullptr;
        const bool brush = e && std::string_view(e->value("model")).starts_with("*");
        if (t.entity > 0 && !brush) {
            if (props_) {
                props_->add_decal(t.entity, sim::bullet_decal(surface_hit(t).material, false, melee_rng_), t.end);
            }
            return;
        }
        std::string decal;
        if (brush && e->classname().starts_with("func_breakable")) {
            // Its material as CBreakable keeps it (0x1010d590: 0 to 9, else 1; no key: 0).
            const int material = static_cast<int>(e->number("material", 0.0f));
            decal = sim::breakable_decal(material >= 0 && material <= 9 ? material : 1, melee_rng_);
        }
        if (decal.empty()) {
            decal = sim::bullet_decal(simulation_->surface(t.texinfo).game_material, false, melee_rng_);
        }
        // OpenBL's: a pane cracks instead, with realistic glass.
        if (crack_glass(t, true)) {
            return;
        }
        // A combat decal (the server's te->Decal passes it so, vampire.dll
        // 0x10356c30); on props it stays (no cvar there in the original).
        if (!world_->add_decal(decal, t.end, 4.0f, t.normal, brush ? t.entity : -1, true) && !brush && props_) {
            // No brush face there: a static prop's (the world's trace takes them in).
            props_->add_decal(-1, decal, t.end);
        }
    }
    void resolve_npc_blow(sim::Player& player, const game::NpcBlow& blow) {
        simulation_->note_combat();
        const sim::Entity* e = simulation_->entity(blow.attacker);
        const sim::Character* attacker = simulation_->character(blow.attacker);
        sim::Character* me = player.character();
        const sim::MeleeWeapon* weapon = npc_combat_.weapon(blow.attacker);
        if (!weapon && e && sim::zombie_class(e->classname())) {
            weapon = zombies_.weapon();
        }
        if (!weapon && e && sim::werewolf_class(e->classname())) {
            weapon = werewolf_.weapon();
        }
        if (!weapon && e && sim::tzimisce_creation_class(e->classname())) {
            weapon = tzimisce_.weapon();
        }
        if (!weapon && e && sim::tzimisce_headclaw_class(e->classname())) {
            weapon = tzimisce_headclaw_.weapon(blow.attacker); // Its head's for a bolt and the charge.
        }
        if (!weapon && e && sim::ming_xiao_class(e->classname())) {
            // Her tentacles', or her spit's for the charge and a spit.
            weapon = blow.attack ? ming_xiao_.weapon(blow.attacker) : ming_xiao_.spit_weapon();
        }
        if (!e || !attacker || !me || !weapon || player.dead()) {
            return;
        }
        sim::MeleeRoll roll = sim::roll_melee(*attacker, *me, *weapon, melee_rng_);
        if (blow.blast) {
            // An energy ball's detonation catching the player: the ball's
            // dice (10 aggravated, DMG_BLAST) less RadiusDamage's falloff
            // (sim::World::radius_damage; the NPCs in reach were hurt
            // there), whose blast throws them away from the thrower (the
            // damage effects). Or a boss's blast
            // (CausePlayerAOEDamage, 0x103c7230: Andrei's charge, the Chang
            // brothers' united attack), whose knockback the player always
            // takes, facing as they were.
            const bool ball = blow.knockback.empty();
            const int taken = player.hurt(*simulation_, *blow.blast, blow.attacker);
            const formats::Vec3 eye = player.eye();
            sim::play_impact_sound(
                *simulation_, simulation_->surface_properties().find("flesh"),
                sim::impact_group(*simulation_, ball ? "item_w_chang_energy_ball" : std::string(e->value("additionalequipment"))),
                taken > 0 ? sim::ImpactOutcome::Norm : sim::ImpactOutcome::Soak, player.id(), eye);
            std::cout << (e->targetname().empty() ? e->classname() : e->targetname())
                      << (ball ? "'s energy ball catches you: " : "'s blast catches you: ") << taken << " damage, "
                      << sim::hit_points(*me) << " left";
            const game::MeleeAttack* r = ball ? nullptr : melee_moves_.reaction(blow.knockback);
            if (r && !player.dead()) {
                fighter_.recoil(*r, player_clock_);
                faced_attack_ = fighter_.count();
                attack_yaw_ = player.facing();
                npc_combat_.player_knocked(fight_clock_ + r->duration);
                std::cout << " (" << r->label << ")";
            }
            std::cout << "\n";
            return;
        }
        if (!blow.attack) {
            // A shot (docs/scripting/melee.md#a-shots-damage): no dodging nor
            // blocking it. Each line of the volley through the player's box
            // meets the player's hitboxes or passes them by, and the player
            // is struck once, by the share of the pellets that met them. The
            // group met does not scale it (the player's TraceAttack,
            // 0x10162c60, scales a damage the dice damage overrides).
            const std::string item = sim::tzimisce_headclaw_class(e->classname())
                                         ? tzimisce_headclaw_.item(blow.attacker)
                                     : sim::ming_xiao_class(e->classname())
                                         ? ming_xiao_.spit_item()
                                         : std::string(e->value("additionalequipment"));
            std::vector<std::array<formats::Vec3, 2>> lines;
            if (blow.shot) {
                lines.push_back(*blow.shot);
            }
            lines.insert(lines.end(), blow.pellets.begin(), blow.pellets.end());
            struct Met {
                std::array<formats::Vec3, 2> line{};
                std::int32_t group = 0, bone = -1;
                std::optional<formats::Vec3> at;
            };
            std::vector<Met> met;
            const auto bones = characters_ && !body_model_.empty()
                                   ? characters_->bone_pose(render::CharacterRenderer::kPlayerBody)
                                   : std::nullopt;
            const formats::MdlFile* mdl = bones ? hitbox_model(body_model_) : nullptr;
            const bool boxes = bones && mdl && !mdl->hitbox_sets.empty();
            for (const auto& line : lines) {
                if (!boxes) {
                    met.push_back({line});
                    continue;
                }
                const auto hit = game::trace_hitboxes(*mdl, *bones, line[0], line[1]);
                if (!hit) {
                    // On past the player, to what it meets: its impact and hole.
                    const sim::Trace on = simulation_->trace(line[0], line[1], {0, 0, 0}, {0, 0, 0},
                                                             sim::contents::Solid | sim::contents::Moveable, blow.attacker);
                    if (on.fraction < 1.0f && !on.start_solid) {
                        show_impact(surface_hit(on), item, sim::ImpactOutcome::Norm);
                        bullet_hole(on, item);
                    }
                    continue;
                }
                const auto& [s0, s1] = line;
                met.push_back({line, hit->group, hit->bone,
                               formats::Vec3{s0[0] + (s1[0] - s0[0]) * hit->fraction, s0[1] + (s1[1] - s0[1]) * hit->fraction,
                                             s0[2] + (s1[2] - s0[2]) * hit->fraction}});
            }
            const std::string who = e->targetname().empty() ? std::string(e->classname()) : std::string(e->targetname());
            if (met.empty()) {
                std::cout << who << "'s shot passes you by" << std::endl;
                return;
            }
            const float multiplier = blow.share * static_cast<float>(met.size());
            const sim::RangedHit h = sim::ranged_damage(*attacker, *me, *weapon, multiplier, melee_rng_);
            const int taken = player.hurt(*simulation_, h.damage, weapon->damage.bits);
            // Each line's impact on the hitbox it met: norm with damage, else soak.
            ImpactHit last = player_blow_hit(player, e->position());
            for (const Met& m : met) {
                ImpactHit hit = player_blow_hit(player, e->position());
                if (m.at) {
                    const auto& [s0, s1] = m.line;
                    const float dx = s0[0] - s1[0], dy = s0[1] - s1[1], dz = s0[2] - s1[2];
                    const float d = std::max(std::sqrt(dx * dx + dy * dy + dz * dz), 1e-3f);
                    hit = character_hit(player.id(), render::CharacterRenderer::kPlayerBody, body_model_, *m.at,
                                        {dx / d, dy / d, dz / d}, m.bone);
                }
                show_impact(hit, item, taken > 0 ? sim::ImpactOutcome::Norm : sim::ImpactOutcome::Soak);
                body_mark(hit, render::CharacterRenderer::kPlayerBody, item, taken <= 0);
                last = hit;
            }
            if (h.damage >= 1.0f) {
                // Blood behind the player, by the NPC's attack value.
                const auto& [s0, s1] = met.back().line;
                bleed(last.point, unit({s1[0] - s0[0], s1[1] - s0[1], s1[2] - s0[2]}), gun_bleed_bits(item),
                      static_cast<float>(h.lethality), player.id());
            }
            std::cout << who << (met.back().group == 1 ? " shoots you in the head" : " shoots you")
                      << (lines.size() > 1 || blow.share < 1.0f
                              ? " (" + std::to_string(met.size()) + " of " +
                                    std::to_string(static_cast<int>(std::lround(1.0f / blow.share))) + " pellets)"
                              : std::string())
                      << ": lethality " << h.lethality << " - soak " << h.soak << " - defence " << h.defense << " = "
                      << h.through << ", " << taken << " damage, " << sim::hit_points(*me) << " left" << std::endl;
            return;
        }
        // Every blow that reaches the player, blocked or not, is one more
        // towards Andrei's roar (MeleeHit's OnVictimHitByMe, 0x10258048),
        // and a burning ghoul croucher's burns them.
        andrei_.landed(blow.attacker);
        if (auto* striker = dynamic_cast<sim::Npc*>(simulation_->entity(blow.attacker))) {
            striker->victim_hit_by_me(*simulation_, player.id());
        }
        const sim::DefenderReaction reaction = sim::defender_reaction(me->rules().health, roll.margin());
        const formats::Vec3 at = player.feet(), from = e->position();
        const game::StruckSide side = game::struck_side(at, player.facing(), from);
        // (A zombie's weapon is its fists, NPCInit's; the others' their
        // additionalequipment.)
        // Its impact: blocked or soaked to nothing, soak; landed, crit.
        const ImpactHit blow_hit = player_blow_hit(player, from);
        const std::string blow_item = sim::zombie_class(e->classname())     ? "item_w_zombie_fists"
                                      : sim::werewolf_class(e->classname()) ? "item_w_werewolf_attacks"
                                      : sim::tzimisce_creation_class(e->classname()) ? tzimisce_.weapon_item()
                                      : sim::tzimisce_headclaw_class(e->classname())
                                          ? tzimisce_headclaw_.item(blow.attacker)
                                      : sim::ming_xiao_class(e->classname())
                                          ? ming_xiao_.item(blow.attacker)
                                          : std::string(e->value("additionalequipment"));
        std::cout << (e->targetname().empty() ? e->classname() : e->targetname()) << " hits you with "
                  << blow.attack->label << ": attack " << roll.attack << " - defence " << roll.defense << " - soak "
                  << roll.soak << " = " << roll.margin();
        // The guard covers blows from in front (the half it faces).
        const float facing = player.facing() / 57.29577951308232f;
        const bool faced = (from[0] - at[0]) * std::cos(facing) + (from[1] - at[1]) * std::sin(facing) > 0;
        if (guarding_ && faced && sim::avoids(reaction)) {
            static constexpr const char* kKinds[] = {"ACT_DODGE_ATTACK", "ACT_DODGE", "ACT_BLOCK", "ACT_BLOCK_HEAVY"};
            if (const game::MeleeAttack* r = melee_moves_.reaction(kKinds[static_cast<int>(reaction)])) {
                fighter_.recoil(*r, player_clock_);
                faced_attack_ = fighter_.count();
                attack_yaw_ = game::struck_yaw(at, from, game::StruckSide::Front);
                std::cout << ", you " << r->label;
            }
            if (sim::attacker_reaction(me->rules().health, roll.margin()) != sim::AttackerReaction::Hit) {
                npc_combat_.recoil(*simulation_, npc_actions_, blow.attacker, fight_clock_);
                std::cout << "; it recoils";
            }
            std::cout << "\n";
            show_impact(blow_hit, blow_item, sim::ImpactOutcome::Soak);
            return;
        }
        const float points = sim::melee_damage(*me, roll, weapon->damage);
        const int taken = player.hurt(*simulation_, points, weapon->damage.bits);
        show_impact(blow_hit, blow_item, taken > 0 ? sim::ImpactOutcome::Crit : sim::ImpactOutcome::Soak);
        if (points >= 1.0f) {
            bleed(blow_hit.point, unit({at[0] - from[0], at[1] - from[1], 0.0f}), weapon->damage.bits,
                  static_cast<float>(weapon->damage.dice), player.id());
        }
        // Knocked back by the side struck (a flying knockback knocks the
        // player down, and up again).
        // A gun in hand, only an attacker whose template has
        // KnockbackRangedPlayer knocks the player back (the werewolf, the
        // gargoyle, the Sheriff ...: the player's CanBeKnockedBack,
        // 0x1016eb20, by the held weapon's ranged flags 0x6000).
        std::string knockback;
        if (blow.hit && (!gun_ready_ || attacker->knockback_ranged_player)) {
            const auto& slots = blow.hit->reactions;
            const auto& slot = slots[static_cast<std::size_t>(side)].empty() ? slots[0] : slots[static_cast<std::size_t>(side)];
            if (!slot.empty()) {
                knockback = slot[std::uniform_int_distribution<std::size_t>(0, slot.size() - 1)(melee_rng_)];
            }
        }
        // A flying knockback throws the player as it throws NPCs (away from
        // the attacker, harder for a higher attack value): the throw, the
        // flight's loop in the air, the landing once down.
        if (std::string_view(knockback).starts_with("ACT_KNOCKBACK_FLYING") && !player.dead()) {
            const float dx = at[0] - from[0], dy = at[1] - from[1];
            const float length = std::max(std::hypot(dx, dy), 1e-3f);
            const auto [ground, up] =
                game::NpcActions::launch_speed(static_cast<float>(attacker->trait(weapon->feat).value_or(0)));
            if (throw_player(player, {dx / length * ground, dy / length * ground, up}, from, knockback)) {
                std::cout << ", " << taken << " damage, " << sim::hit_points(*me) << " left (thrown: "
                          << knockdown_->into->label << ")\n";
                return;
            }
            knockback = "ACT_KNOCKBACK_FLYING_LAND";
        }
        const game::MeleeAttack* r = knockback.empty() ? nullptr : melee_moves_.reaction(knockback);
        if (r && !player.dead()) {
            fighter_.recoil(*r, player_clock_);
            faced_attack_ = fighter_.count();
            attack_yaw_ = game::struck_yaw(at, from, side);
            // Knocked back: NPCs hold their attacks until it is over and a
            // second more.
            npc_combat_.player_knocked(fight_clock_ + r->duration);
        }
        std::cout << ", " << taken << " damage, " << sim::hit_points(*me) << " left" << (r ? " (" + r->label + ")" : "")
                  << "\n";
    }
    bool fists_ = false;    // Readied.
    // The frenzy's prey (docs/scripting/frenzy.md), when it last tried to
    // feed on it, and whether that was refused (it is struck from then on).
    sim::EntityId frenzy_target_ = sim::kNoEntity;
    float frenzy_tried_ = -10;
    float frenzy_attacked_ = -10; // When its last attack began (the player's clock).
    static constexpr float kFrenzyRun = 192.952f; // frenzy_aggressive_run's ground speed.
    bool frenzy_strikes_ = false;
    float frenzy_near_since_ = 0; // Since when it has been within 90 units, in a straight line.
    std::vector<formats::Vec3> frenzy_way_; // The nodes still to pass on the way to it.
    float frenzy_closest_ = 0;   // The nearest it has come to the prey,
    float frenzy_closer_at_ = 0; // and when, by 16 units or more.
    std::map<sim::EntityId, float> frenzy_unreachable_; // Prey let be, until when.
    double frenzy_heard_ = 0;                  // The last noise turned to (its world time),
    std::optional<formats::Vec3> frenzy_noise_; // and where, while the turn lasts.
    formats::Vec3 frenzy_planned_{};        // Where it was when the way was planned.
    game::NavGraph::Avoid frenzy_avoid_;          // Links and first nodes it stuck on, for this prey;
    std::optional<formats::Vec3> frenzy_passed_; // the node last passed on the way;
    formats::Vec3 frenzy_leg_{};                 // the node it heads for,
    float frenzy_leg_best_ = 0;                  // the nearest it has come to it,
    float frenzy_leg_at_ = 0;                    // and when, by 4 units or more.
    float frenzy_replan_ = 0;
    float fight_clock_ = 0; // Seconds walked on the world's clock (slowed by Celerity): NPCs, feeding.
    float player_clock_ = 0; // Seconds walked on the player's: their attacks.
    // The world's clock against the scene's: slower by the player's
    // Celerity rate; the scene's when it goes back.
    float world_clock_ = 0;
    std::optional<float> last_scene_time_;
    float world_time(float scene) {
        const sim::Player* player = simulation_ ? simulation_->player() : nullptr;
        const float rate = walking_ && player && player->character() ? sim::celerity_rate(*player->character()) : 1.0f;
        if (!last_scene_time_ || scene < *last_scene_time_) {
            world_clock_ = scene;
        } else {
            world_clock_ += (scene - *last_scene_time_) / rate;
        }
        last_scene_time_ = scene;
        return world_clock_;
    }
    std::uint32_t faced_attack_ = 0; // The attack attack_yaw_ was taken for.
    float attack_yaw_ = 0;           // The facing of the attack under way.
    sim::MeleeWeapon melee_weapon_;      // item_w_fists' activation.
    std::mt19937 melee_rng_{std::random_device{}()};
    std::optional<render::PlayerBody> body_;
    std::tuple<int, bool, int> body_key_{-1, false, 0}; // Clan, gender and armour the model was chosen for.
    std::string body_model_;
    std::vector<render::TranslucentItem> translucent_;
};

// --- Main menu -------------------------------------------------------------

// The main menu's scene (client.dll's CVMainMenu): resource/
// MainMenuParticles.txt's skybox turning about the camera, and two effects
// 1.5 x camera_near in front of it: MM_menu_emitter's red glow over the label
// under the mouse and MM_cursor_emitter's sparks at the mouse. The file's own
// Particle entries (clouds, clan names, embers) are read by the original but
// never added (its loop drops them), so they are not drawn here either.
class MenuScene {
public:
    MenuScene(rhi::Device& device, const vfs::GameFileSystem& gfs) : assets_(gfs) {
        if (const auto data = gfs.read("resource/MainMenuParticles.txt")) {
            const auto doc = formats::parse_keyvalues(
                std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
            for (const auto& root : doc.roots) {
                auto number = [&](const char* key, float fallback) {
                    const formats::KvNode* n = root.find(key);
                    return n ? static_cast<float>(std::atof(n->value.c_str())) : fallback;
                };
                fov_ = number("camera_fov", fov_);
                near_ = number("camera_near", near_);
                rotation_ = number("camera_rotation", rotation_);
                if (const formats::KvNode* n = root.find("default_skybox")) {
                    sky_name_ = n->value;
                }
                if (const formats::KvNode* n = root.find("music")) {
                    music_ = n->value;
                }
            }
        }
        materials_ = std::make_unique<render::MaterialSystem>(device, assets_);
        try {
            sky_ = std::make_unique<render::SkyRenderer>(device, *materials_, sky_name_);
        } catch (const std::exception& e) {
            std::cout << "main menu sky: " << e.what() << "\n";
        }
        particles_ = std::make_unique<render::ParticleRenderer>(device, assets_);
        cursor_ = particles_->add("MM_cursor_emitter", {});
        glow_ = particles_->add("MM_menu_emitter", {});
        // The game's fov is horizontal at 4:3; the camera takes the vertical angle.
        camera_.fov = glm::degrees(2.0f * std::atan(std::tan(glm::radians(fov_) * 0.5f) * 0.75f));
    }

    const std::string& music() const { return music_; }

    // The label under the mouse (none: the glow fades) and the mouse, in
    // pixels of a `width` x `height` screen.
    void point(std::optional<render::UiRect> label, float mouse_x, float mouse_y, float width, float height,
               float dt) {
        // Both effects fade in and out (CVMainMenu: a 0..255 level, 4 x it as
        // the strength of each particle as it starts); a quarter second
        // either way here.
        glow_level_ = std::clamp(glow_level_ + (label ? dt : -dt) * 4.0f, 0.0f, 1.0f);
        if (label) {
            label_ = *label;
        }
        auto at = [&](float x, float y) {
            // A screen point on the plane 1.5 x camera_near in front of the camera.
            const float d = 1.5f * near_;
            const float tv = std::tan(glm::radians(camera_.fov) * 0.5f), th = tv * width / height;
            const glm::vec3 f = camera_.forward();
            const glm::vec3 r = glm::normalize(glm::cross(f, glm::vec3(0, 0, 1)));
            const glm::vec3 u = glm::cross(r, f);
            return camera_.position + f * d + r * ((2 * x / width - 1) * th * d) - u * ((2 * y / height - 1) * tv * d);
        };
        auto vec = [](const glm::vec3& v) { return particles::Vec3{v.x, v.y, v.z}; };
        if (glow_) {
            particles::SystemPlacement p;
            const glm::vec3 corner = at(label_.x, label_.y);
            const glm::vec3 right = at(label_.x + label_.w, label_.y) - corner;
            const glm::vec3 down = at(label_.x, label_.y + label_.h) - corner;
            p.area = std::array<particles::Vec3, 3>{vec(corner), vec(right), vec(down)};
            // Each particle as it starts: the fade times K over the label's
            // area in pixels, so a dense, dim cloud. CVMainMenu's K is 500,
            // which here comes out about five times brighter than footage of
            // the original (its particle manager must scale by something we
            // do not); K is measured instead (docs/UI.md#main-menu).
            constexpr float kGlow = 60.0f;
            p.color_scale = glow_level_ * kGlow / std::max(label_.w * label_.h, 1.0f);
            particles_->place(*glow_, vec(corner + right * 0.5f + down * 0.5f), p);
        }
        if (cursor_) {
            particles::SystemPlacement p;
            particles_->place(*cursor_, vec(at(mouse_x, mouse_y)), p);
        }
    }

    void draw(rhi::CommandList& cmd, float aspect, float time) {
        camera_.yaw = rotation_ * time;
        const glm::mat4 projection = camera_.projection(aspect), view = camera_.view();
        if (sky_) {
            sky_->draw(cmd, to_array(projection * glm::mat4(glm::mat3(view))));
        }
        const glm::vec3 eye = camera_.position;
        particles_->update(time, {eye.x, eye.y, eye.z});
        translucent_.clear();
        particles_->collect_translucent({eye.x, eye.y, eye.z}, 0, translucent_);
        render::sort_back_to_front(translucent_);
        const auto m = to_array(projection * view);
        const auto v = to_array(view);
        particles_->begin_translucent(m, {v[0], v[4], v[8]}, {v[1], v[5], v[9]}, {eye.x, eye.y, eye.z});
        for (const render::TranslucentItem& item : translucent_) {
            particles_->draw_translucent_item(cmd, item.index);
        }
    }

private:
    render::AssetSource assets_;
    std::unique_ptr<render::MaterialSystem> materials_;
    std::unique_ptr<render::SkyRenderer> sky_;
    std::unique_ptr<render::ParticleRenderer> particles_;
    std::optional<std::size_t> cursor_, glow_;
    std::vector<render::TranslucentItem> translucent_;
    viewer::Camera camera_;
    std::string sky_name_ = "MM_Skybox";
    std::string music_ = "music/Vampire_Theme_Mono.wav";
    float fov_ = 45.0f, near_ = 2.0f, rotation_ = 0.0f;
    float glow_level_ = 0.0f;
    render::UiRect label_;
};

// Each file read once per file system: every NPC with a face reads its own
// and the shared expressions.vfe and phoneme sets.
std::optional<formats::ExpressionSet> read_vfe(const vfs::GameFileSystem& gfs, const std::string& path) {
    static std::map<std::pair<const vfs::GameFileSystem*, std::string>, std::optional<formats::ExpressionSet>> cache;
    if (const auto it = cache.find({&gfs, path}); it != cache.end()) {
        return it->second;
    }
    std::optional<formats::ExpressionSet> set;
    if (const auto data = gfs.read(path)) {
        try {
            set = formats::parse_vfe(*data);
        } catch (const std::exception& e) {
            std::cout << path << ": " << e.what() << "\n";
        }
    }
    return cache.emplace(std::pair{&gfs, path}, std::move(set)).first->second;
}

// A face with a power's expression on it (a hit's Expression): resting
// and talking, at full weight (SetExpression's 1). *OpenBL's:* it comes and
// goes at once; the original fades it over 0.15 s.
game::DispositionFace power_face(game::DispositionFace d, const std::string& expression) {
    if (!expression.empty()) {
        d.expression = expression;
        d.talking_expression = expression;
        d.intensity = 1.0f;
    }
    return d;
}

// An NPC's face: its expressions (expressions/<model name>_expressions.vfe,
// then the shared expressions/expressions.vfe for names it lacks), the
// default phoneme set by its gender (phonemes_male for men) and its own
// (<model name>_phonemes.vfe), and its model's phoneme filter.
game::Face load_face(const vfs::GameFileSystem& gfs, const sim::Entity& npc) {
    const std::string model = formats::normalize_game_path(npc.value("model"));
    std::string name = model.substr(model.rfind('/') + 1);
    name = name.substr(0, name.rfind('.'));
    float filter_min = 0.0f, filter_max = 0.0f;
    if (const auto file = gfs.model(model)) {
        try {
            const formats::MdlFile& mdl = *file;
            filter_min = mdl.phoneme_filter_min;
            filter_max = mdl.phoneme_filter_max;
        } catch (const std::exception& e) {
            std::cout << model << ": " << e.what() << "\n";
        }
    }
    return game::Face(read_vfe(gfs, "expressions/" + name + "_expressions.vfe"),
                      read_vfe(gfs, "expressions/expressions.vfe"),
                      read_vfe(gfs, npc.number("base_gender") != 0.0f ? "expressions/phonemes_male.vfe"
                                                                       : "expressions/phonemes.vfe"),
                      read_vfe(gfs, "expressions/" + name + "_phonemes.vfe"), filter_min, filter_max,
                      static_cast<std::uint32_t>(npc.id()) * 2654435761u);
}

// A voice's line: the phonemes beside it (line11_col_e.mp3: line11_col_e.lip),
// the loud stretches its choreography marks (line11_col_e.vcd, "loud"
// events), its expression events, and the choreography's events for the
// body (silence, sequence, gesture), by start: those of the actor that says
// the line (game::line_speaker), or of every actor where none names it.
// Inactive actors and channels are left out, as the scene leaves them out.
struct VoiceLine {
    formats::LipFile lip;
    std::vector<std::pair<float, float>> loud;
    std::vector<game::ExpressionEvent> expressions;
    std::shared_ptr<const std::vector<formats::VcdEvent>> events;
    std::string actor; // Who says it in its scene; empty: no scene names it.
};
VoiceLine voice_line(const vfs::GameFileSystem& gfs, const std::string& voice) {
    const std::string stem = voice.substr(0, voice.rfind('.'));
    VoiceLine line;
    if (const auto data = gfs.read(stem + ".lip")) {
        line.lip = formats::parse_lip({reinterpret_cast<const char*>(data->data()), data->size()});
    }
    auto events = std::make_shared<std::vector<formats::VcdEvent>>();
    if (const auto data = gfs.read(stem + ".vcd")) {
        const auto scene = formats::parse_vcd({reinterpret_cast<const char*>(data->data()), data->size()});
        const formats::VcdActor* speaker = game::line_speaker(scene, voice);
        if (speaker) {
            line.actor = speaker->name;
        }
        for (const auto& actor : scene.actors) {
            if (speaker && &actor != speaker) {
                continue;
            }
            for (const auto& channel : actor.channels) {
                if (!actor.active || !channel.active) {
                    continue;
                }
                for (const auto& event : channel.events) {
                    if (event.type == "loud") {
                        line.loud.emplace_back(event.start, event.end);
                    } else if (event.type == "expression") {
                        line.expressions.push_back({event.param2, event.start, event.end, event.ramp});
                    } else if (event.type == "silence" || event.type == "sequence" || event.type == "gesture" ||
                               event.type == "python" || event.type == "bodysound") {
                        events->push_back(event);
                    }
                }
            }
        }
    }
    std::stable_sort(events->begin(), events->end(),
                     [](const formats::VcdEvent& a, const formats::VcdEvent& b) { return a.start < b.start; });
    line.events = std::move(events);
    return line;
}

// The time the game steps by each frame. The clock's intervals between
// frames scatter about the display's (measured with vsync on a 144 Hz
// display: 5.8 to 11.3 ms where each frame is shown 6.9 ms after the last),
// and a game stepped by them moves unevenly across evenly shown frames: the
// world judders as the player runs. So a frame steps by the mean of the
// last twenty intervals, what that leaves owing to the clock paid back a
// twentieth a frame (the game keeps time with its sound); an interval far
// from the usual (a hitch, a load, the first frames) is taken as it is.
class FramePacer {
public:
    float step(float raw) {
        if (count_ >= 4) {
            const float usual = mean();
            if (raw > usual * 2.5f || raw < usual * 0.25f) {
                count_ = 0;
                owed_ = 0.0f;
                return raw;
            }
        }
        recent_[next_] = raw;
        next_ = (next_ + 1) % recent_.size();
        count_ = std::min(count_ + 1, recent_.size());
        if (count_ < 4) {
            return raw;
        }
        const float usual = mean();
        const float used = usual + std::clamp(owed_ * 0.05f, -0.1f * usual, 0.1f * usual);
        owed_ += raw - used;
        return used;
    }

private:
    float mean() const {
        float sum = 0.0f;
        for (std::size_t i = 0; i < count_; ++i) {
            sum += recent_[i];
        }
        return sum / static_cast<float>(count_);
    }
    std::array<float, 20> recent_{};
    std::size_t next_ = 0, count_ = 0;
    float owed_ = 0.0f; // Clock time not yet stepped (negative: stepped ahead of it).
};

// The options' frame rate limit (fps_max): a frame starts no sooner than
// the limit's interval after the one before, on a schedule, so the rate
// holds on average; a frame later than a whole interval starts the
// schedule again from now. The original's frame filter (engine.dll
// 0x2008ba30) spins, skipping frames until the interval has passed;
// OpenBL's sleeps through most of it.
class FrameLimiter {
public:
    // Before a frame: waits out what is left of `interval` seconds (0: none).
    void wait(double interval) {
        using Clock = std::chrono::steady_clock;
        if (interval <= 0.0) {
            next_.reset();
            return;
        }
        const auto period = std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(interval));
        auto now = Clock::now();
        if (next_ && now < *next_) {
            platform::wait_precisely(std::chrono::duration<double>(*next_ - now).count());
            now = *next_;
        }
        next_ = next_ && now - *next_ < period ? *next_ + period : now + period;
    }

private:
    std::optional<std::chrono::steady_clock::time_point> next_; // When the next frame may start.
};

int run(const Options& options) {
    // The developer console (docs/UI.md#console): what the viewer writes
    // to standard output shows in it too, as the engine's messages show in
    // the original's.
    game::Console console;
    const auto console_capture = console.capture(std::cout);
    if (options.developer) {
        console.set_cvar("developer", "1");
    }
    platform::Window window({"VTMBRemastered Viewer", options.width, options.height});
    auto device = rhi::create_vulkan_device(window, {options.validation, options.vsync});
    const auto info = device->info();
    std::cout << "renderer: " << info.backend << " on " << info.adapter << "\n";

    {
        std::unique_ptr<vfs::GameFileSystem> gfs;
        // OpenBL's own files: the settings and saves are in `play_dir`, the
        // user folder itself, or with mods their set's folder.
        const std::filesystem::path user_dir = options.user_dir ? *options.user_dir : platform::user_data_dir();
        std::filesystem::path play_dir = user_dir;
        if (options.game_dir) {
            std::vector<std::string> wanted = options.mods;
            if (options.mod_set) {
                play_dir = user_dir / "modsets" / *options.mod_set;
                if (wanted.empty()) {
                    wanted = vfs::read_mod_set(play_dir);
                }
            }
            const vfs::ModOrder order = vfs::resolve_mods(*options.game_dir, user_dir / "mods", wanted);
            if (options.mod_set && !options.mods.empty() && !vfs::write_mod_set(play_dir, order.mods)) {
                std::cout << "mod set: cannot write to " << play_dir.string() << "\n";
            }
            if (!options.mod_set && !order.mods.empty()) {
                play_dir = user_dir / "modsets" / vfs::unnamed_set(order.mods);
            }
            std::vector<std::string> folders;
            for (const vfs::ModInfo& mod : order.mods) {
                folders.push_back(mod.dir.string());
            }
            gfs = std::make_unique<vfs::GameFileSystem>(*options.game_dir, folders);
            for (const vfs::ModInfo& mod : gfs->mods()) {
                std::cout << "mod: " << mod.name << (mod.version.empty() ? "" : " " + mod.version) << " ("
                          << mod.dir.string() << ")\n";
            }
            for (const std::string& note : order.notes) {
                std::cout << "mods: " << note << "\n";
            }
            if (const auto patched = gfs->patched_files(); !patched.empty()) {
                std::cout << "mods: " << patched.size() << " tables patched\n";
            }
            for (const auto& p : gfs->patch_problems()) {
                std::cout << "mods: " << gfs->mods()[p.mod].id << "'s patch of " << p.path << ": " << p.message << "\n";
            }
            for (const auto& file : gfs->skipped_packs()) {
                std::cout << "not mounted (a pack number before it is missing): " << file.string() << "\n";
            }
            for (const auto& file : gfs->native_code()) {
                std::cout << "not run (32-bit code for the original's program): " << file.string() << "\n";
            }
        }
        viewer::Camera camera;
        // --fov follows the game's convention (default_fov 75): horizontal at a
        // 4:3 aspect, whatever the window shape. The camera takes the vertical
        // angle (59.86 degrees for 75), confirmed against original screenshots.
        camera.fov = glm::degrees(2.0f * std::atan(std::tan(glm::radians(options.fov) * 0.5f) * 0.75f));
        std::unique_ptr<render::UiRenderer> ui_renderer; // The in-game UI, kept through level changes.
        std::unique_ptr<ui::Hud> hud;
        std::unique_ptr<ui::DialogueBox> dialogue_box;
        // The character screen (C; L opens its quest log), and whether it is open.
        std::unique_ptr<ui::CharacterSheet> sheet;
        bool sheet_open = false;
        // The quest log's region on show, so leaving it (closed, another
        // tab or region) sees the quests there (quest_log_close).
        std::optional<std::string> quest_log_shown;
        // The quest log's region was set for this opening of the sheet.
        bool sheet_region_picked = false;
        // Experience spent while the sheet is open; closing it keeps the raises.
        std::unique_ptr<sim::Advancement> advancement;
        bool sheet_drawn = false;
        std::size_t sheet_click = 0; // The next of --sheet-clicks.
        std::unique_ptr<ui::Inventory> inventory; // I.
        bool inventory_open = options.inventory;
        audio::Mixer mixer;
        // --record-audio: the whole run's mix, written as it ends.
        struct Recording {
            audio::Mixer& mixer;
            const std::optional<std::filesystem::path>& to;
            ~Recording() {
                if (to) {
                    const std::vector<float> mix = mixer.take_recording();
                    std::ofstream(*to, std::ios::binary)
                        .write(reinterpret_cast<const char*>(mix.data()), static_cast<std::streamsize>(mix.size() * sizeof(float)));
                }
            }
        } recording{mixer, options.record_audio};
        if (options.record_audio) {
            mixer.record();
        }
        std::cout << "audio: " << (mixer.has_device() ? "playing on the default device" : "no device, silent") << "\n";
        // The interface's sounds: flat, at full volume (the character
        // screen's, client.dll 0x1017c680: volume 1, no falloff).
        auto play_ui = [&](const std::string& path) {
            if (const auto data = gfs ? gfs->read("sound/" + path) : std::nullopt) {
                try {
                    mixer.play(formats::decode_wav(*data));
                } catch (const std::exception& e) {
                    std::cout << path << ": " << e.what() << "\n";
                }
            }
        };
        // A button of the character screen is held down: it clicks again as
        // it comes up.
        bool sheet_button_held = false;
        // The map's sounds (its schemes' music and ambience, ambient_generic),
        // heard from the view.
        std::unique_ptr<game::SoundPlayer> world_sounds;
        if (gfs) {
            world_sounds = std::make_unique<game::SoundPlayer>(mixer, *gfs);
            // The engine's sound effects (docs/AUDIO.md#room-effects).
            if (const auto data = gfs->read("scripts/dsp_presets.txt")) {
                mixer.set_dsp_presets(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
            }
        }
        bool snapshot_pending = false; // snapshot pressed: the next frame is written.
        int snapshot_count = 0;        // The engine's count, from 0 at the start.
        // The voice of the NPC line being said, and which line it is.
        audio::Mixer::Sound voice = 0;
        std::uint64_t voiced = 0;
        // The conversation `voiced` counts the lines of: each one counts
        // its own from 1, so a new one's first line is new whatever the
        // last one's count was.
        const game::Dialogue* voiced_talk = nullptr;
        // An NPC's line made ready to be heard: its voice and speaker. It is
        // said as it is given (kVoiceDelay 0). Recordings of the original
        // have its voice 0.45 to 0.54 s after a reply is picked, but its
        // dialogue code sets no such wait (CDialog::Pick, 0x100e4bd0, hands
        // the NPC the line at once, and the NPC starts it at its next think
        // when it is free: 0x102c1400), so the gap is the original's own
        // latency somewhere between there and the speaker, not a rule to
        // copy (docs/formats/dialogue.md).
        struct PendingVoice {
            // Read and decoded as the line is given, so that nothing stalls
            // when it starts: the sound (none: the line has no voice), its
            // file, its lip-sync and choreography.
            std::shared_future<std::shared_ptr<const formats::AudioClip>> clip; // Decoded on a thread: it is said once that is done.
            std::string path;
            VoiceLine line;
            sim::EntityId npc = sim::kNoEntity;
            // Who says it: its scene's actor (game::line_speaker_entity),
            // the Mandarin on Johnny's TV for some of Johnny's lines; else npc.
            sim::EntityId speaker = sim::kNoEntity;
            float at = 0; // On the scene's clock.
        };
        std::optional<PendingVoice> pending_voice;
        // The voice began after its conversation was over (the line pressed
        // through before it was heard): it is said all the same.
        bool voice_trails = false;
        sim::EntityId voice_npc = sim::kNoEntity; // Whose voice plays: the NPC talked to.
        sim::EntityId voice_face = sim::kNoEntity; // Whose mouth moves with it (PendingVoice::speaker).
        constexpr float kVoiceDelay = 0.0f;
        // The voiced line's choreography for the body, and whether the player cut it short.
        std::shared_ptr<const std::vector<formats::VcdEvent>> line_events;
        bool line_cut = false;
        // The faces of the NPCs talked to: expressions, loud expressions and
        // lip-sync; and the disposition each was last given.
        std::map<sim::EntityId, game::Face> faces;
        float hud_opacity = 1.0f, box_opacity = 0.0f; // Conversations fade one for the other.
        float cinebars = 0.0f; // The cinematic bars, 0 to 1 (docs/scripting/camera_tracks.md#the-cinematic-bars).
        float picked_at = -1e9f; // When the player last picked a reply, on the scene's clock.
        bool box_seen = false;   // The box has been up in this conversation: it comes back quicker.
        bool sneak_spotted = false;                   // The sneak HUD's "!" last frame.
        // The disposition and AI state each face was last given.
        std::map<sim::EntityId, std::tuple<std::pair<std::string, int>, game::NpcFaceState, std::string>> face_dispositions;
        // The same for the NPCs not in `faces`, whose faces are set once.
        std::map<sim::EntityId, std::tuple<std::pair<std::string, int>, game::NpcFaceState, std::string>> resting_faces;
        float resting_clock = 1.0f;
        std::map<sim::EntityId, sim::SoundId> world_voiced; // The PlayDialogFile line each face was given.
        // The dialogue camera: the NPC's shot while talking, then back to the
        // player's eyes; and the view it left.
        std::optional<game::ShotCamera> shot_camera;
        bool shot_talk = false; // The shot is a conversation's: it cuts back at the end.
        bool shot_cut = false;  // It cuts back at the end (a conversation's, a lock's).
        sim::EntityId shot_npc = sim::kNoEntity;
        // A map's camera_cinematic has it (World::cinematic_shot): the
        // entities its Named points follow, by slot, and whether the
        // player's body is drawn.
        bool shot_cine = false;
        std::array<sim::EntityId, 4> shot_named{sim::kNoEntity, sim::kNoEntity, sim::kNoEntity, sim::kNoEntity};
        bool shot_draws_player = false;
        std::uint64_t shot_serial_seen = 0;       // The world's shot_serial() last followed,
        const sim::World* shot_world = nullptr;   // and the world (a new map's starts afresh).
        sim::EntityId talk_shot_for = sim::kNoEntity; // The conversation whose shot was set.
        bool talk_shotless = false; // It has none: the view is the player's (a call, a shot named nowhere).
        game::CameraView player_view;
        // A camera track has the view (docs/scripting/camera_tracks.md): the
        // player's own field of view, to go back to.
        std::optional<float> track_fov;
        double hud_clock = 0.0; // Seconds, for the HUD's messages.
        std::unique_ptr<game::Session> session; // Outlives the scene drawing its map.
        // Death: the death sign (vdata/signs/death.txt) over the game, then,
        // once clicked away ("disconnect"), the main menu with Reload, Load
        // Game and Main Menu. `death_shown`: this death has had its sign.
        std::unique_ptr<ui::Sign> death_sign;
        // The signs the player reads (game_sign, prop_sign;
        // docs/scripting/signs.md): the window, the sign shown, how it
        // closes while the game runs, and whether it paused the game.
        std::unique_ptr<ui::Sign> sign_window;
        sim::EntityId sign_entity = sim::kNoEntity;
        std::optional<float> sign_attack_after;
        bool sign_any_press = false;
        bool sign_paused = false;
        // Travel (docs/scripting/travel.md): the cab's and the sewers' maps,
        // and the loading screen shown as a level loads (drawn for a frame,
        // then the next map is loaded).
        std::unique_ptr<ui::TravelMap> travel_map;
        std::unique_ptr<ui::InfoWindow> info_window; // game_text's DisplayWindow.
        // The console's window, and whether opening it paused the game.
        std::unique_ptr<ui::ConsoleDialog> console_dialog;
        bool console_paused = false;
        // A computer in use (docs/scripting/computers.md): its terminal and
        // the entity, until the player quits it.
        std::unique_ptr<ui::TerminalScreen> terminal_screen;
        std::unique_ptr<game::Terminal> terminal;
        sim::EntityId terminal_entity = sim::kNoEntity;
        bool computer_used = false; // --computer done.
        bool terminal_keypad = false;
        // The computers' screens, painted in the game's own terminal font
        // (client.dll's) onto their monitors; the view goes up to the one in
        // use. Idle, a computer shows its screen saver, moved about.
        std::optional<game::TerminalFont> terminal_font;
        if (const auto dll = gfs->read("cl_dlls/client.dll")) {
            terminal_font = game::TerminalFont::find(
                std::span(reinterpret_cast<const std::uint8_t*>(dll->data()), dll->size()));
        }
        std::cout << "terminal font: " << (terminal_font ? "client.dll's" : "not found (terminals drawn over the view)")
                  << std::endl;
        // A keypad's title: prop_keypad.txt's TitleText for its text_id.
        auto keypad_title = [&](const sim::Entity& keypad) {
            if (const auto data = gfs->read("vdata/hackterminals/prop_keypad.txt")) {
                return formats::keypad_title(formats::parse_keyvalues(std::string_view(
                                                 reinterpret_cast<const char*>(data->data()), data->size())),
                                             keypad.value("text_id"))
                    .value_or("");
            }
            return std::string();
        };
        // Hacking_Strings, the terminals' words.
        auto strings_of = [](const sim::World& w) {
            if (const sim::Rules* rules = w.rules()) {
                if (const auto it = rules->name_tables.find("Hacking_Strings"); it != rules->name_tables.end()) {
                    return it->second;
                }
            }
            return std::vector<std::string>{};
        };
        // What a screen shows: its cells and its cursor, the blink's phase.
        auto screen_key = [](const game::TerminalDisplay& display, bool cursor) {
            std::string key(1, cursor ? '1' : '0');
            key += std::to_string(display.cursor_x()) + "," + std::to_string(display.cursor_y()) +
                   (display.cursor_shown() ? "+" : "-");
            for (int y = 0; y < display.rows(); ++y) {
                for (int x = 0; x < display.columns(); ++x) {
                    const std::uint16_t c = display.cell(x, y);
                    key += static_cast<char>(c & 0xFF);
                    key += static_cast<char>(c >> 8);
                }
            }
            return key;
        };
        struct ComputerScreen {
            bool keypad = false;
            std::string title;         // A keypad's.
            std::optional<game::TerminalDisplay> last; // A keypad's screen as its use left it.
            std::string shown;         // What a keypad's screen shows now (its cells and cursor).
            std::string saver;         // Its terminal's "screen saver".
            int columns = 36, rows = 24, scheme = 0;
            float delay = 2.0f, start = 0.0f; // ss_delay, ss_start.
            double next = 0;           // When the saver moves next.
            bool painted = false;
        };
        std::map<sim::EntityId, ComputerScreen> computer_screens;
        std::string computer_screens_map;
        const Scene* computer_screens_scene = nullptr;
        double terminal_clock = 0;
        // A computer's sounds all play on one channel of it (0x101f5950:
        // the entity's voice channel), so a new one cuts the last short.
        sim::SoundId terminal_sound = 0;
        std::string terminal_shown;    // What is painted for the terminal in use.
        float terminal_blend = 0.0f;   // The view on its way to the screen (0 to 1).
        std::optional<render::PropRenderer::ScreenRect> terminal_rect;
        bool terminal_view = false;
        std::mt19937 saver_rng(std::random_device{}());
        constexpr float kTerminalViewTime = 0.5f; // The move to the screen and back (footage).
        // The screen fills this much of the view's height (footage: 355 of 720 rows).
        constexpr float kTerminalViewFill = 0.493f;
        std::unique_ptr<ui::LoadingScreen> loading_screen;
        std::vector<game::LoadingTip> loading_tips;
        std::mt19937 tip_rng(std::random_device{}());
        bool loading_shown = false;
        int new_game_frames = 0; // New Game's loading screen: frames left before the map loads.
        bool death_shown = false;
        double wall_clock = 0.0; // Seconds, for the sign's MinShowTime.
        auto player_dead = [&]() {
            return session && session->world().player() && session->world().player()->dead();
        };
        std::unique_ptr<Scene> scene;
        // The main menu: before a game, and over one with Escape (the game
        // stops meanwhile); its scene, its music, and the save last loaded
        // (Reload).
        std::unique_ptr<MenuScene> menu_scene;
        std::unique_ptr<ui::MainMenu> main_menu;
        bool menu_open = false;
        float menu_clock = 0.0f;
        audio::Mixer::Sound music = 0;
        std::optional<std::filesystem::path> last_save;
        // The load menu over the main menu, and where the saves are.
        formats::Localization ui_strings; // resource/gameui_english.txt.
        std::unique_ptr<ui::LoadDialog> load_dialog;
        // A question over the menus, and what OK then does.
        std::unique_ptr<ui::ConfirmDialog> confirm_dialog;
        std::unique_ptr<ui::HotkeysWindow> hotkeys_window; // K (docs/UI.md#hotkeys).
        std::function<void()> on_confirm;
        bool quit_requested = false;
        std::size_t menu_click = 0, menu_frames = 0; // --menu-clicks.
        bool load_open = false;
        // Character creation (New Game): the wizard's pop-ups, then the sheet
        // editing the new character; its session gets a map on Accept.
        formats::KvDocument wizard_doc; // charcreatewizard.txt.
        std::unique_ptr<game::Wizard> wizard;
        std::unique_ptr<ui::WizardScreen> wizard_screen;
        std::size_t creation_click = 0, creation_frames = 0; // --menu-clicks on the creation sheet.
        std::unique_ptr<sim::Creation> creation;
        std::unique_ptr<Scene> creation_scene; // Drawn under creation's screens (the game's map waits).
        bool creating = false;
        // The render thread (docs/ARCHITECTURE.md, decision 7): it draws the
        // map's frame and submits it while the next frame's simulation runs
        // here. Joined before anything it draws with is changed or let go;
        // made after all of that, so it is gone (joined) first.
        viewer::RenderThread render_thread;
        // The options menu and the settings it edits (the original's
        // defaults; kept for this run only).
        std::unique_ptr<ui::OptionsDialog> options_dialog;
        bool options_open = false;
        game::Settings settings;
        // The model panel's turn by dragging, and the model it is for.
        float panel_yaw = 0.0f;
        bool panel_dragging = false;
        std::string panel_model;
        // The key bindings and options (docs/UI.md#options): cfg/default.cfg's,
        // then the user's cfg/config.cfg (OpenBL keeps it in its user folder,
        // not the game's), written again by the options' OK. A mod set starts
        // with the settings of the game without mods.
        game::Bindings bindings;
        const std::filesystem::path config_path = play_dir / "cfg" / "config.cfg";
        if (gfs) {
            bindings = game::Bindings::defaults(*gfs);
            const std::filesystem::path from =
                std::filesystem::exists(config_path) ? config_path : user_dir / "cfg" / "config.cfg";
            if (std::ifstream in{from}) {
                const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                bindings.run(text, &settings);
                std::cout << "options: " << from.string() << "\n";
            }
        }
        g_bindings = &bindings;
        auto save_config = [&]() {
            std::error_code ec;
            std::filesystem::create_directories(config_path.parent_path(), ec);
            if (std::ofstream out{config_path}) {
                out << game::config_text(bindings, settings);
            } else {
                std::cout << "options: cannot write " << config_path.string() << "\n";
            }
        };
        // Anti-aliasing (OpenBL's; docs/RENDERING.md#anti-aliasing): the
        // options' samples, set before the scenes make their pipelines.
        // Capture runs take 1 (single-sampled, as the shots were made), or
        // --msaa's.
        // Sharp reflections (OpenBL's; docs/RENDERING.md#cubemaps-drawn-from-the-map):
        // the options' size for the next map loaded. Capture runs keep the
        // stored cubemaps (as the shots were made), or take --cubemaps'.
        auto map_cubemap_size = [&]() -> std::uint32_t {
            return options.cubemaps                        ? *options.cubemaps
                   : options.screenshot || options.shots ? 0u
                                                         : game::cubemap_size(settings);
        };
        auto apply_msaa = [&]() {
            render_thread.join();
            device->set_msaa(options.msaa                         ? *options.msaa
                             : options.screenshot || options.shots ? 1u
                                                                   : game::msaa_samples(settings));
            // Tone mapping's float views: their pipelines' variants made with
            // the pipelines (the next map's, at its load).
            device->prepare_float_targets(options.tone_mapping ? *options.tone_mapping
                                                               : !(options.screenshot || options.shots) &&
                                                                     settings.tone_mapping);
        };
        apply_msaa();
        // The screen (OpenBL's): the Resolution list is the display's
        // full-screen sizes (as the original's lists its adapter's modes),
        // with the window's own if it is not one of them. --size and capture
        // runs keep the window they ask for, and their options do not move it.
        const bool fixed_screen = options.size_given || options.screenshot || options.shots;
        std::vector<std::pair<std::uint32_t, std::uint32_t>> sizes = window.display_sizes();
        if (sizes.empty()) {
            sizes = {{1920, 1080}, {1600, 1200}, {1280, 1024}, {1280, 720}, {1024, 768}, {800, 600}, {640, 480}};
        }
        {
            const auto window_size = window.framebuffer_size();
            const auto wanted = !fixed_screen && settings.screen_width && settings.screen_height
                                    ? std::pair{settings.screen_width, settings.screen_height}
                                    : window_size;
            if (std::find(sizes.begin(), sizes.end(), wanted) == sizes.end()) {
                sizes.insert(std::find_if(sizes.begin(), sizes.end(),
                                          [&](const auto& s) { return s.first * s.second < wanted.first * wanted.second; }),
                             wanted);
            }
            settings.resolution = static_cast<int>(std::find(sizes.begin(), sizes.end(), wanted) - sizes.begin());
        }
        // The window as the options have it: in a window of the Resolution's
        // size, or the whole screen (borderless at the desktop's size, else
        // in that display mode).
        auto apply_screen = [&]() {
            if (fixed_screen) {
                return;
            }
            render_thread.join();
            const auto [w, h] = sizes[static_cast<std::size_t>(
                std::clamp(settings.resolution, 0, static_cast<int>(sizes.size()) - 1))];
            settings.screen_width = w;
            settings.screen_height = h;
            if (settings.windowed) {
                window.set_fullscreen(false);
                if (window.framebuffer_size() != std::pair{w, h}) {
                    window.set_size(w, h);
                }
            } else {
                window.set_fullscreen(true, w, h);
            }
        };
        if (!fixed_screen && (!settings.windowed || settings.screen_width)) {
            apply_screen();
        }
        // What the viewer does with them: the mouse, the volume, subtitles.
        int fov_cheat = 0; // The fov cheat's (m_iFOV; docs/UI.md#cheats); 0: the options'.
        auto apply_settings = [&]() {
            camera.degrees_per_pixel = game::degrees_per_pixel(settings);
            camera.reverse = settings.reverse_mouse;
            camera.mouse_filter = settings.mouse_filter;
            camera.mouse_look = settings.mouse_look;
            render_thread.join();
            device->set_output_gamma(game::output_gamma(settings)); // The original's gamma ramp.
            apply_msaa();
            // Vertical sync (OpenBL's): --no-vsync turns it off for the run,
            // and capture runs keep it on, as they were made.
            device->set_vsync(options.vsync && (settings.vsync || options.screenshot || options.shots));
            // The field of view (OpenBL's), horizontal at 4:3 as --fov's;
            // --fov and capture runs keep theirs. A shot's and a track's
            // lenses are their own: the view they give back gets it.
            if (fov_cheat > 0 || (!options.fov_given && !options.screenshot && !options.shots)) {
                const float horizontal = fov_cheat > 0 ? static_cast<float>(fov_cheat) : settings.fov;
                const float fov =
                    glm::degrees(2.0f * std::atan(std::tan(glm::radians(horizontal) * 0.5f) * 0.75f));
                if (track_fov) {
                    *track_fov = fov;
                } else if (!shot_camera) {
                    if (scene) {
                        scene->set_player_fov(camera, fov);
                    } else {
                        camera.fov = fov;
                    }
                }
            }
            mixer.set_volume(settings.volume);
            mixer.set_dsp_enabled(settings.environmental_effects); // dsp_on.
            mixer.set_high_quality(settings.high_quality_audio);   // OpenBL's: the sinc resampling.
            mixer.set_ducking(settings.dialogue_ducking);          // OpenBL's: ducking under conversations.
            mixer.set_3d(settings.sound_3d);                       // OpenBL's: surround, rear cue.
            mixer.set_headphones(settings.headphones);             // OpenBL's: two ears.
            if (world_sounds) {
                world_sounds->set_room_reverb(settings.room_reverb); // OpenBL's, these three.
                world_sounds->set_distance_effects(settings.distance_effects);
                world_sounds->set_even_voices(settings.even_voices);
                world_sounds->set_storm_sounds(settings.storm_sounds);
            }
            if (dialogue_box) {
                dialogue_box->show_npc_line = options.dialogue_npc_lines || settings.subtitles;
            }
        };
        std::map<std::string, std::string> map_titles;
        // OpenBL's own saves: the user folder's save/, or the mod set's
        // (never the game's). Those from before the sets are all in the
        // user folder's.
        const std::filesystem::path user_saves = play_dir / "save";
        const std::filesystem::path shared_saves = user_dir / "save";
        auto last_click = std::chrono::steady_clock::now() - std::chrono::seconds(10);
        std::filesystem::path save_dir;
        if (options.save_dir) {
            save_dir = *options.save_dir;
        } else if (const char* env = std::getenv("OPENBL_SAVE_DIR")) {
            save_dir = env;
        } else if (gfs) {
            save_dir = gfs->played_dir() / "save";
        }
        bool first_map = true; // --show and --input apply to the first map only.
        // The game ends: its scene and session gone.
        auto end_game = [&]() {
            render_thread.join();
            scene.reset();
            shot_camera.reset();
            faces.clear();
            face_dispositions.clear();
            resting_faces.clear();
            world_voiced.clear();
            mixer.stop(voice);
            voice = 0;
            pending_voice.reset();
            sheet_open = inventory_open = false;
            session.reset();
        };
        // A new game's session, the last one ended.
        auto new_session = [&]() {
            end_game();
            game::SessionOptions session_options{options.clan, options.female, {}, {}};
            // Script output (print statements): the console alone, as the
            // original's goes to its console and not onto the screen.
            session_options.output = [](std::string_view text) {
                std::cout.write(text.data(), static_cast<std::streamsize>(text.size()));
            };
            // The physics stepped a frame at a time, as the original's.
            session_options.on_new_world = [](sim::World& w) { w.physics().set_frame_limited(true); };
            session = std::make_unique<game::Session>(*gfs, session_options);
        };
        auto begin_map = [&](bool from_save) {
            // The player's name, as scripts read it (`cvar.name`): a save's
            // own, kept on its character.
            if (sim::Player* p = session->world().player(); from_save && sheet && p && p->character() &&
                                                             !p->character()->player_name.empty()) {
                sheet->name = p->character()->player_name;
            }
            session->scripts().set_cvar("name", sheet ? sheet->name : "unnamed");
            render_thread.join();
            auto map = std::make_unique<MapScene>(*device, *gfs, *session, options, first_map, map_cubemap_size());
            first_map = false;
            camera.render_from.reset(); // The new map's walking places it again.
            if (from_save) {
                map->follow_player(camera, true);
            } else {
                map->place_camera(camera);
            }
            scene = std::move(map);
            window.set_title("VTMBRemastered Viewer - " + session->map() + " - " + info.adapter);
        };
        auto start_map = [&](const std::string& name) {
            new_session();
            session->start(name);
            begin_map(false);
            last_save.reset();
        };
        auto load_game = [&](const std::filesystem::path& path) {
            // An original save: its map, walking where its player stood.
            std::ifstream in(path, std::ios::binary);
            if (!in) {
                throw std::runtime_error("cannot read " + path.string());
            }
            std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            new_session();
            // OpenBL's own saves are text starting with their root's name.
            const std::string_view text(bytes.data(), bytes.size());
            const bool own = text.substr(0, 12) == "\"OpenBLSave\"";
            const auto view = own ? session->load_game(text) : session->load_save(std::as_bytes(std::span(bytes)));
            begin_map(true);
            camera.pitch = -view[0]; // Saves keep Source's pitch, down positive.
            camera.yaw = view[1];
            last_save = path;
            std::cout << "loaded " << path.filename().string() << ": " << session->map() << "\n";
            for (const std::string& change : session->mod_changes()) {
                std::cout << "save: made with other mods; now " << change << "\n";
            }
            if (!own) {
                const game::LoadedEntities& e = session->loaded_entities();
                std::cout << "save: " << e.restored << " entities restored, " << e.removed << " removed, "
                          << e.created << " made again of " << e.unmatched_saved << " made while playing, "
                          << e.events << " events queued, " << e.dead << " dead\n";
            }
        };
        // OpenBL's own save of the game being played.
        auto write_save = [&](const std::filesystem::path& path, const std::string& title) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
            const std::string text = session->save_game({-camera.pitch, camera.yaw}, title);
            std::ofstream out(path, std::ios::binary);
            out << text;
            std::cout << (out ? "saved " : "could not save ") << path.string() << '\n';
            hud->message(out ? "Game saved." : "Could not save the game.", hud_clock);
        };
        // A pop-up of the wizard by name (its questions, or a warning).
        auto open_wizard = [&](const std::string& name) {
            wizard = std::make_unique<game::Wizard>(
                wizard_doc, static_cast<std::uint32_t>(std::chrono::steady_clock::now().time_since_epoch().count()));
            wizard->start(name);
            wizard_screen->next();
        };
        // createplayer (client.dll 0x10173640, run by sp_genesisdevice_1's
        // trigger): character creation over the game, which waits, from the
        // wizard's first question.
        auto open_creation = [&]() {
            if (creating || !session) {
                return;
            }
            creation_scene = std::make_unique<EmptyScene>(*device, *gfs);
            creation.reset();
            sheet->creation = nullptr;
            sheet->name.clear();
            sheet->tab = ui::CharacterSheet::Tab::Sheet;
            sheet_open = inventory_open = false;
            creating = true;
            menu_open = false;
            open_wizard("Help_Popup0");
        };
        // A console line the scripts ran (`ccmd`): createplayer opens
        // creation; OpenBL carries out no other yet.
        auto run_console = [&](const std::string& line) {
            const game::Console::Args args = game::Console::tokenize(line);
            if (!args.empty() && console.has(args[0])) {
                console.execute(line, game::Console::Source::Script);
            } else {
                std::cout << "console: " << line << "\n";
            }
        };
        // New Game (client.dll 0x10067775): the game ends and "map
        // sp_genesisdevice_1" starts the next, a box whose player stands in a
        // trigger (newplayer) that sets G.Story_State to -5 and runs
        // createplayer. Its first step is taken at once, so creation opens
        // before a frame of the box is drawn.
        auto start_creation = [&]() {
            start_map("sp_genesisdevice_1");
            scene->set_walking(true, camera); // A game, played: the player moves (and touches triggers).
            session->world().update_touches();
            session->advance(0.0);
            for (const std::string& line : session->scripts().take_console_commands()) {
                run_console(line);
            }
        };
        // New Game from the menu: the loading screen first. No vloadtips
        // comes with "map sp_genesisdevice_1", so client.dll's panel picks
        // its own tip, for story state -6 and no clan (0x101674b2): the one
        // tip of that state, "The World of Darkness...", as footage shows.
        auto begin_new_game = [&]() {
            if (!loading_screen) {
                start_creation();
                return;
            }
            loading_screen->open(game::pick_loading_tip(loading_tips, -6, "", tip_rng));
            loading_screen->set_progress(0.5f);
            new_game_frames = 2;
        };
        // What an answer decided: a clan (the sheet then shows it, its points
        // spent as the wizard spends them), or, at the end, the sheet as it is.
        auto after_answer = [&]() {
            if (!session) {
                return;
            }
            const sim::Rules& rules = session->rules();
            if (!wizard->clan().empty() && (!creation || !formats::iequals(creation->template_name(), wizard->clan()))) {
                creation = std::make_unique<sim::Creation>(rules, wizard->clan(), wizard->gender().value_or(1));
                if (const formats::LevelingTemplate* t = creation->chargen_template()) {
                    creation->auto_level(*t);
                }
                sheet->creation = creation.get();
                sheet->tab = ui::CharacterSheet::Tab::Sheet;
            }
            if (wizard->running()) {
                return;
            }
            const bool cancel = wizard->cancelled();
            const int gender = wizard->gender().value_or(1);
            if (wizard->reset_stats() && creation) {
                creation->reset();
            }
            wizard.reset();
            if (cancel) {
                // Back to the main menu, nothing made: the genesis map's game
                // ends too ("disconnect", 0x1017346e).
                creating = false;
                creation.reset();
                creation_scene.reset();
                sheet->creation = nullptr;
                end_game();
                scene = std::make_unique<EmptyScene>();
                menu_open = true;
                window.set_text_input(false);
                return;
            }
            if (!creation) {
                // Straight to the sheet: the default character (cfg/default.cfg's
                // default_clan, player_brujah), points unspent, the Base tab.
                creation = std::make_unique<sim::Creation>(rules, "Player_Brujah", gender);
                sheet->creation = creation.get();
                sheet->tab = ui::CharacterSheet::Tab::Base;
            }
        };
        // Accept (a name first): the player becomes the character made, then
        // the game goes on (v_unpause) and "teleport_player firetrans"
        // (client.dll 0x1017432c) puts the player in the genesis map's
        // trigger under the box, which changes the level to sp_theatre: the
        // Embrace.
        auto accept_creation = [&]() {
            if (sheet->name.empty()) {
                open_wizard("Misc_Popup_NoName");
                return;
            }
            sim::Character made = creation->character();
            made.player_name = sheet->name;
            made.init_hotkeys(); // Creation's Accept sends init_hotkeys (client.dll 0x101811f4).
            creation->accept_autolevel(made); // And the AutoLevel chosen (0x10174217).
            sheet->creation = nullptr;
            sheet->typing_name = false;
            sheet->tab = ui::CharacterSheet::Tab::Sheet;
            creation.reset();
            creation_scene.reset();
            creating = false;
            window.set_text_input(false);
            session->scripts().set_cvar("name", sheet->name); // Its `name "..."` (0x10174138).
            session->give_player_character(std::move(made));
            session->world().teleport_player("firetrans");
            last_save.reset();
        };
        if (gfs) {
            ui_renderer = std::make_unique<render::UiRenderer>(*device, *gfs);
            hud = std::make_unique<ui::Hud>(*ui_renderer);
            death_sign = std::make_unique<ui::Sign>(*ui_renderer);
            sign_window = std::make_unique<ui::Sign>(*ui_renderer);
            travel_map = std::make_unique<ui::TravelMap>(*ui_renderer);
            info_window = std::make_unique<ui::InfoWindow>(*ui_renderer);
            terminal_screen = std::make_unique<ui::TerminalScreen>(*ui_renderer);
            loading_screen = std::make_unique<ui::LoadingScreen>(*ui_renderer);
            if (const auto data = gfs->read("vdata/system/loadingtips.txt")) {
                loading_tips = game::parse_loading_tips(formats::parse_keyvalues(
                    std::string_view(reinterpret_cast<const char*>(data->data()), data->size())));
            }
            dialogue_box = std::make_unique<ui::DialogueBox>(*ui_renderer);
            sheet = std::make_unique<ui::CharacterSheet>(*ui_renderer);
            inventory = std::make_unique<ui::Inventory>(*ui_renderer);
            if (const auto data = gfs->read("resource/gameui_english.txt")) {
                ui_strings = formats::parse_localization(*data);
            }
            main_menu = std::make_unique<ui::MainMenu>(*ui_renderer, ui_strings);
            load_dialog = std::make_unique<ui::LoadDialog>(*ui_renderer, ui_strings);
            confirm_dialog = std::make_unique<ui::ConfirmDialog>(*ui_renderer, ui_strings);
            hotkeys_window = std::make_unique<ui::HotkeysWindow>(*ui_renderer);
            console_dialog = std::make_unique<ui::ConsoleDialog>(*ui_renderer, console);
            std::vector<std::string> resolutions;
            for (const auto& [w, h] : sizes) {
                resolutions.push_back(std::to_string(w) + " x " + std::to_string(h));
            }
            options_dialog =
                std::make_unique<ui::OptionsDialog>(*ui_renderer, ui_strings, game::KeyTable::load(*gfs),
                                                    game::Bindings::defaults(*gfs), resolutions);
            map_titles = game::map_titles(*gfs);
            if (const auto data = gfs->read("vdata/system/charcreatewizard.txt")) {
                wizard_doc = formats::parse_keyvalues(
                    std::string_view(reinterpret_cast<const char*>(data->data()), data->size()));
            }
            wizard_screen = std::make_unique<ui::WizardScreen>(*ui_renderer);
            if (options.sheet) {
                sheet_open = true;
                sheet->tab = *options.sheet == "info"     ? ui::CharacterSheet::Tab::Info
                             : *options.sheet == "quests" ? ui::CharacterSheet::Tab::QuestLog
                                                          : ui::CharacterSheet::Tab::Sheet;
            }
            dialogue_box->show_npc_line = options.dialogue_npc_lines;
        }
        // The console's commands (docs/UI.md#console): the engine's that
        // OpenBL has the means for; what it does not know, typed, is run as
        // Python in __main__, as the original's (engine.dll 0x2002e9f0).
        if (gfs) {
            console.set_reader([&](std::string_view path) -> std::optional<std::string> {
                const auto data = gfs->read(path);
                if (!data) {
                    return std::nullopt;
                }
                return std::string(reinterpret_cast<const char*>(data->data()), data->size());
            });
        }
        console.set_fallback([&](std::string_view text) {
            if (session) {
                session->scripts().exec_console(text);
            } else {
                // OpenBL's: no game, so no Python to run it in.
                const game::Console::Args args = game::Console::tokenize(text);
                std::cout << "Unknown command \"" << (args.empty() ? std::string(text) : args.front()) << "\"\n";
            }
        });
        auto close_console = [&]() {
            if (console_dialog) {
                console_dialog->close();
            }
        };
        console.add_command("toggleconsole", "Show/hide the console.", [&](const game::Console::Args&) {
            if (!console_dialog || options.console == 0) {
                return; // As the original's: only with -console, -toconsole or -dev.
            }
            if (console_dialog->is_open()) {
                console_dialog->close();
            } else {
                console_dialog->open(session && !menu_open);
            }
        });
        // A game ended for another started from the console: creation's
        // screens given up first (as its cancel gives them up).
        auto leave_creation = [&]() {
            if (!creating) {
                return;
            }
            creating = false;
            creation.reset();
            creation_scene.reset();
            wizard.reset();
            if (sheet) {
                sheet->creation = nullptr;
            }
        };
        console.add_command("map", "Start playing on specified map.", [&](const game::Console::Args& args) {
            if (args.size() < 2) {
                std::cout << "Usage:  map <map>\n";
                return;
            }
            const std::string name = args[1];
            if (!gfs || !gfs->exists("maps/" + name + ".bsp")) {
                std::cout << "map load failed: " << name << " not found or invalid\n";
                return;
            }
            close_console(); // As the original's map closes it.
            leave_creation();
            try {
                start_map(name);
                menu_open = load_open = options_open = false;
            } catch (const std::exception& e) {
                std::cout << "map load failed: " << e.what() << "\n";
                end_game();
                scene = std::make_unique<EmptyScene>();
                menu_open = true;
            }
        });
        console.add_command("maps", "Displays list of maps.", [&](const game::Console::Args& args) {
            if (!gfs) {
                return;
            }
            auto lower = [](std::string t) {
                std::transform(t.begin(), t.end(), t.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
                return t;
            };
            const std::string filter = args.size() > 1 && args[1] != "*" ? lower(args[1]) : "";
            std::vector<std::string> names;
            for (const std::string& f : gfs->list_files()) {
                const std::string lowered = lower(f);
                if (lowered.starts_with("maps/") && lowered.ends_with(".bsp") && lowered.find('/', 5) == std::string::npos) {
                    std::string name = f.substr(5, f.size() - 9);
                    if (filter.empty() || lower(name).starts_with(filter)) {
                        names.push_back(std::move(name));
                    }
                }
            }
            std::sort(names.begin(), names.end());
            names.erase(std::unique(names.begin(), names.end()), names.end());
            for (const std::string& n : names) {
                std::cout << n << "\n"; // OpenBL's list: the names map takes.
            }
        });
        // save and load: OpenBL's own saves in the user folder (F9's "save
        // quick" among them); load takes the game's .sav files too.
        console.add_command("save", "Saves current game.", [&](const game::Console::Args& args) {
            if (args.size() < 2) {
                std::cout << "Usage:  save <savename>\n";
                return;
            }
            if (!session || creating || menu_open || player_dead()) {
                std::cout << "Not playing a local game.\n";
                return;
            }
            std::string title = args[1];
            if (formats::iequals(args[1], "quick")) {
                const auto it = ui_strings.tokens.find("GameUI_QuickSave");
                title = it != ui_strings.tokens.end() ? it->second : "Quick Save";
            }
            write_save(user_saves / (args[1] + ".oblsave"), title);
        });
        console.add_command("load", "Load a saved game.", [&](const game::Console::Args& args) {
            if (args.size() < 2) {
                std::cout << "Usage:  load <filename>\n";
                return;
            }
            std::filesystem::path path = user_saves / (args[1] + ".oblsave");
            if (!std::filesystem::exists(path) && !save_dir.empty()) {
                path = save_dir / (args[1] + ".sav");
            }
            if (!std::filesystem::exists(path)) {
                std::cout << "Can't load " << args[1] << ".\n";
                return;
            }
            close_console();
            leave_creation();
            try {
                load_game(path);
                menu_open = load_open = options_open = false;
            } catch (const std::exception& e) {
                std::cout << "Can't load " << args[1] << ": " << e.what() << "\n";
                end_game();
                scene = std::make_unique<EmptyScene>();
                menu_open = true;
            }
        });
        console.add_command("disconnect", "Disconnect game from server.", [&](const game::Console::Args&) {
            if (!session) {
                return;
            }
            leave_creation();
            end_game();
            scene = std::make_unique<EmptyScene>();
            last_save.reset();
            window.set_title("VTMBRemastered Viewer - " + info.adapter);
            menu_open = true;
        });
        console.add_command("quit", "Exit the engine.", [&](const game::Console::Args&) { quit_requested = true; });
        console.add_command("exit", "Exit the engine.", [&](const game::Console::Args&) { quit_requested = true; });
        // Key bindings, kept in the user's config.cfg as the options' are.
        console.add_command("bind", "Bind a key.", [&](const game::Console::Args& args) {
            if (args.size() < 2) {
                std::cout << "bind <key> [command] : attach a command to a key\n";
                return;
            }
            if (args.size() == 2) {
                const std::string command = bindings.command(args[1]);
                if (command.empty()) {
                    std::cout << "\"" << args[1] << "\" is not bound\n";
                } else {
                    std::cout << "\"" << args[1] << "\" = \"" << command << "\"\n";
                }
                return;
            }
            std::string command = args[2];
            for (std::size_t i = 3; i < args.size(); ++i) {
                command += " " + args[i];
            }
            bindings.bind(args[1], command);
            save_config();
        });
        console.add_command("unbind", "Unbind a key.", [&](const game::Console::Args& args) {
            if (args.size() < 2) {
                std::cout << "unbind <key> : remove commands from a key\n";
                return;
            }
            bindings.unbind(args[1]);
            save_config();
        });
        console.add_command("unbindall", "Unbind all keys.", [&](const game::Console::Args&) {
            bindings.unbind_all();
            save_config();
        });
        // The cheats (docs/UI.md#cheats; vampire.dll 0x100d27b0 to
        // 0x100d3e30): sv_cheats (the engine's, 0) lets noclip, god,
        // notarget, give, fov and impulse work; without it they do nothing
        // and say nothing, as the original's. kill, buddha and giftxp need
        // it not. Each is the player's, in a game.
        console.add_cvar("sv_cheats", "0", "Allow cheats such as impulse 101");
        auto cheats = [&]() {
            const auto v = console.cvar("sv_cheats");
            return v && std::atof(v->c_str()) != 0.0;
        };
        auto cheat_player = [&]() -> sim::Player* {
            return session && !creating ? session->world().player() : nullptr;
        };
        console.add_command("noclip", "Toggle. Player becomes non-solid and flies.", [&](const game::Console::Args&) {
            sim::Player* p = cheat_player();
            if (!cheats() || !p) {
                return;
            }
            const bool on = !p->noclip();
            const bool found = p->set_noclip(session->world(), on);
            std::cout << (on ? "noclip ON\n" : "noclip OFF\n");
            if (!found) {
                std::cout << "Can't find the world\n";
            }
        });
        console.add_command("god", "Toggle. Player becomes invulnerable.", [&](const game::Console::Args&) {
            if (sim::Player* p = cheat_player(); cheats() && p) {
                p->god = !p->god;
                std::cout << (p->god ? "godmode ON\n" : "godmode OFF\n");
            }
        });
        console.add_command("notarget", "Toggle. Player becomes hidden to NPCs.", [&](const game::Console::Args&) {
            if (sim::Player* p = cheat_player(); cheats() && p) {
                p->notarget = !p->notarget;
                std::cout << (p->notarget ? "notarget ON\n" : "notarget OFF\n");
            }
        });
        console.add_command("buddha", "Toggle.  Player takes damage but won't die. (Shows red cross when health is zero)",
                            [&](const game::Console::Args&) {
                                if (sim::Player* p = cheat_player()) {
                                    p->buddha = !p->buddha;
                                    std::cout << (p->buddha ? "Buddha Mode on...\n" : "Buddha Mode off...\n");
                                }
                            });
        console.add_command("kill", "kills the player", [&](const game::Console::Args&) {
            if (sim::Player* p = cheat_player()) {
                p->kill(session->world());
            }
        });
        // giftxp N: OpenBL's: N added to the experience (clamped to the
        // stat's range), where the original sets it to N (CVStatList_t::SetBase
        // of Experience, 0x100d3dac); without N it says how, where the
        // original sets it to 0.
        console.add_command("giftxp", "Free XP for all!", [&](const game::Console::Args& args) {
            sim::Player* p = cheat_player();
            sim::Character* c = p ? p->character() : nullptr;
            if (!c) {
                return;
            }
            if (args.size() < 2) {
                std::cout << "Usage:  giftxp <experience>\n";
                return;
            }
            c->add("Experience", std::atoi(args[1].c_str()));
        });
        console.add_command("fov", "Change players FOV", [&](const game::Console::Args& args) {
            if (!cheats() || !cheat_player()) {
                return;
            }
            if (args.size() < 2) {
                std::cout << "\"fov\" is \"" << fov_cheat << "\"\n";
                return;
            }
            fov_cheat = std::atoi(args[1].c_str());
            apply_settings();
        });
        // impulse: the cheats' impulses (CheatImpulseCommands, 0x10172e60).
        // 101 (0x101731f8): 999 rounds of every ammunition, the guns, melee
        // weapons and armour, a lockpick, the blood packs, $1000; quietly
        // (gEvilImpulse101: no pickup sounds or notices).
        console.add_command("impulse", "", [&](const game::Console::Args& args) {
            sim::Player* p = cheat_player();
            sim::Character* c = p ? p->character() : nullptr;
            if (!cheats() || !c || args.size() < 2) {
                return;
            }
            const int impulse = std::atoi(args[1].c_str());
            if (impulse != 101) {
                // Valve's own (76 a grunt, 106 and on the AI's node
                // viewers...): OpenBL's message.
                std::cout << "impulse " << impulse << ": not in OpenBL\n";
                return;
            }
            const sim::Rules& rules = c->rules();
            auto give_rounds = [&](std::string_view type, int rounds) {
                // OpenBL keeps rounds by gun: each gun firing them.
                for (const auto& [gun, def] : rules.item_defs) {
                    if (formats::iequals(def.ammo_type, type)) {
                        c->give_ammo(gun, rounds);
                    }
                }
            };
            for (const char* type : {"MediumRound", "AnacondaRound", "CrossbowBolt", "DesertEagle_Round",
                                     "Glock_17cRound", "Ithica_M37Round", "Mac_10Round", "Remington_M_700Round",
                                     "Steyr_AugRound", "Super_ShotgunRound", "UziRound", "FlameThrowerRound",
                                     "ThirtyeightRound"}) {
                give_rounds(type, 999);
            }
            for (const char* item : {"item_g_lockpick", "item_w_colt_anaconda", "item_w_deserteagle",
                                     "item_w_ithaca_m_37", "item_w_mac_10", "item_w_supershotgun", "item_w_uzi",
                                     "item_w_katana", "item_w_bush_hook", "item_w_tire_iron", "item_w_knife",
                                     "item_w_baseball_bat", "item_w_sledgehammer", "item_a_hvy_cloth",
                                     "item_a_lt_leather", "item_a_hvy_leather", "item_a_body_armor",
                                     "item_g_bluebloodpack", "item_g_bloodpack", "item_g_eldervitaepack"}) {
                if (rules.item_defs.count(item) && c->can_carry_one_more(item)) {
                    ++c->items[item];
                }
            }
            give_rounds("BloodRound", 2);
            give_rounds("BlueBloodRound", 1);
            p->input(session->world(), "MoneyAdd", "1000", p->id(), p->id());
        });
        // The player's items, by the scripts' GiveItem (OpenBL's: the
        // original's give makes the entity at the player).
        console.add_command("give", "Give item to player.", [&](const game::Console::Args& args) {
            if (!cheats()) {
                return; // As the original's (0x100d2b45).
            }
            if (args.size() < 2) {
                std::cout << "Usage:  give <item>\n";
                return;
            }
            if (!session || !session->world().player()) {
                std::cout << "give: not in a game\n";
                return;
            }
            std::string name;
            for (const char c : args[1]) {
                if (c != '"' && c != '\\') {
                    name += c;
                }
            }
            session->scripts().exec_console("__import__('vampire').FindPlayer().GiveItem(\"" + name + "\")");
        });
        console.add_command("createplayer", "Character creation.", [&](const game::Console::Args&) {
            close_console();
            open_creation();
        });
        console.add_command("thirdperson", "Switch to thirdperson camera.", [&](const game::Console::Args&) {
            if (scene) {
                scene->set_third_person(true);
            }
        });
        console.add_command("firstperson", "Switch to firstperson camera.", [&](const game::Console::Args&) {
            if (scene) {
                scene->set_third_person(false);
            }
        });
        // The options' cvars (config_text's names, the original's and
        // OpenBL's own): read from the options and set through them, then
        // applied and kept in config.cfg as the options menu's OK keeps them.
        {
            auto option_value = [&](const std::string& name) -> std::string {
                std::istringstream text(game::config_text(bindings, settings));
                std::string line;
                while (std::getline(text, line)) {
                    const game::Console::Args t = game::Console::tokenize(line);
                    if (t.size() >= 2 && formats::iequals(t[0], name)) {
                        return t[1];
                    }
                }
                return {};
            };
            std::istringstream text(game::config_text(bindings, settings));
            std::string line;
            while (std::getline(text, line)) {
                const game::Console::Args t = game::Console::tokenize(line);
                if (t.size() < 2 || formats::iequals(t[0], "bind") || formats::iequals(t[0], "unbindall") ||
                    console.has(t[0])) {
                    continue;
                }
                const std::string name = t[0];
                const bool screen = name.starts_with("screen_");
                console.add_cvar(
                    name, "", [option_value, name]() { return option_value(name); },
                    [&, name, screen](const std::string& value) {
                        const game::Settings before = settings;
                        bindings.run(name + " \"" + value + "\"", &settings);
                        if (screen) {
                            const std::pair wanted{settings.screen_width, settings.screen_height};
                            const auto it = std::find(sizes.begin(), sizes.end(), wanted);
                            if (it == sizes.end()) {
                                std::cout << name << ": " << wanted.first << " x " << wanted.second
                                          << " is not one of the screen's sizes\n";
                                settings = before;
                                return;
                            }
                            settings.resolution = static_cast<int>(it - sizes.begin());
                            apply_screen();
                        }
                        apply_settings();
                        save_config();
                    });
            }
        }
        if (options.map || options.load) {
            if (options.load) {
                load_game(*options.load);
            } else {
                start_map(*options.map);
            }
            menu_open = options.menu;
            sheet_open = options.sheet.has_value();
            inventory_open = options.inventory;
            if (options.barter) {
                if (const formats::Vendor* v = session->rules().vendor(*options.barter)) {
                    inventory->open_shop(*v, 0, 0, session->world());
                    inventory_open = true;
                } else {
                    throw std::runtime_error("no vendor " + *options.barter);
                }
            }
        } else if (gfs) {
            scene = std::make_unique<EmptyScene>();
            menu_open = true;
        } else {
            scene = std::make_unique<CubeScene>(*device, gfs.get());
            camera.position = {-260.0f, -140.0f, 180.0f};
            camera.yaw = 28.0f;
            camera.pitch = -22.0f;
            window.set_title("VTMBRemastered Viewer - " + info.adapter);
        }
        apply_settings();
        if (gfs && options.create) {
            start_creation();
            // Answers given on the command line (screenshots).
            for (const int pick : options.wizard_picks) {
                if (!wizard) {
                    break;
                }
                if (const auto a = wizard_screen->key(*wizard, pick)) {
                    wizard->choose(*a);
                } else if (!wizard->shown_actions().empty()) {
                    wizard->choose(wizard->shown_actions().front());
                }
                after_answer();
            }
            if (options.accept && creation && !wizard) {
                sheet->name = *options.accept;
                accept_creation();
            }
        }
        if (gfs && options.options_menu) {
            const std::string names[] = {"keyboard", "mouse", "audio", "video", "visual", "gameplay"};
            const auto at = std::find(std::begin(names), std::end(names), *options.options_menu);
            menu_open = true;
            options_open = true;
            options_dialog->open(settings, bindings,
                                 static_cast<ui::OptionsDialog::Tab>(at == std::end(names) ? 0 : at - names));
        }
        if (gfs && options.load_menu) {
            menu_open = true;
            load_open = true;
            load_dialog->open(game::list_saves({save_dir, user_saves}, shared_saves, map_titles));
        }
        if (gfs && options.save_menu && session) {
            menu_open = true;
            load_open = true;
            load_dialog->open(game::list_saves(user_saves, map_titles), ui::LoadDialog::Mode::Save);
        }
        if (gfs && options.confirm) {
            menu_open = true;
            confirm_dialog->open(*options.confirm, *options.confirm);
        }
        if (options.position) {
            camera.position = *options.position;
        }
        if (options.angles) {
            camera.pitch = options.angles->x;
            camera.yaw = options.angles->y;
        }
        if (options.walk) {
            scene->set_walking(true, camera);
        }
        if (options.talk && session) {
            // After --pos and --walk: the NPC turns to where the player stands.
            session->advance(0.1); // The map's start-up scripts first (who is there).
            const auto found = session->world().find_by_name(*options.talk);
            if (found.empty() || !session->start_dialogue(found.front())) {
                throw std::runtime_error("cannot talk with " + *options.talk);
            }
            for (const int pick : options.picks) {
                if (game::Dialogue* d = session->dialogue()) {
                    d->waits() ? d->continue_() : d->choose(static_cast<std::size_t>(pick - 1));
                }
            }
        }

        const auto start_time = std::chrono::steady_clock::now();
        struct Shot {
            std::string name;
            glm::vec3 position;
            float pitch, yaw;
        };
        std::vector<Shot> shots;
        if (options.shots) {
            std::ifstream list(*options.shots);
            if (!list) {
                throw std::runtime_error("cannot read shot list " + options.shots->string());
            }
            std::string line;
            while (std::getline(list, line)) {
                std::istringstream in(line);
                Shot s;
                if (line.empty() || line[0] == '#' || !(in >> s.name >> s.position.x >> s.position.y >> s.position.z >> s.pitch >> s.yaw)) {
                    continue;
                }
                shots.push_back(s);
            }
            std::filesystem::create_directories(options.shots_dir);
        }
        std::size_t shot_index = 0;
        int shot_frame = 0;
        constexpr int kShotSettleFrames = 3;

        const bool interactive = !options.screenshot && shots.empty();
        if (interactive) {
            std::cout << "controls: right mouse look, WASD move, E/Q or Space/Ctrl up and down, Shift fast, wheel speed,\n"
                         "          V walk (Space jump, Ctrl crouch, Shift walk slowly, E use, Z third person) or fly again,\n"
                         "          C copy the view as --pos/--angles, P pause the scene clock, Esc the main menu (quits the test cube)\n";
        }
        std::string title = session ? "VTMBRemastered Viewer - " + session->map() : "VTMBRemastered Viewer";
        auto last = start_time;
        auto title_time = start_time;
        int title_frames = 0;
        float scene_clock = 0.0f; // Wall-clock seconds, stopped while paused.
        bool paused = false;
        bool looking = false;
        // The console's start (-console, --console-line, --console-entry)
        // done, and whether it was open the frame before.
        bool console_started = false, console_was_open = false;
        bool console_entry_typed = !options.console_entry || options.console_entry->empty();
        int frame = 0;
        // Sequence captures step the game by a frame of the sequence each
        // frame, so that movement and animation keep time with each other.
        const bool fixed_step = options.screenshot && options.sequence > 0;
        FramePacer frame_pacer;
        float run_time = 0.0f; // Seconds since the start, as --hold reads them.
        // OPENBL_FRAME_PROFILE=N: the first N frames' times, each with the
        // profile's parts over a millisecond (for the stall as a map starts).
        const int profiled_frames = [] {
            const char* v = std::getenv("OPENBL_FRAME_PROFILE");
            return v ? std::atoi(v) : 0;
        }();
        std::map<std::string, double> frame_totals = Profile::snapshot();
        auto frame_began = std::chrono::steady_clock::now();
        int profiled = 0;
        // After a level change, once the new map's first frame has run: the
        // parsed models only the last map used are let go.
        bool trim_models = false;
        // Each frame waits out the frame rate limit before it reads the
        // input; capture runs go as fast as they can.
        FrameLimiter frame_limiter;
        auto next_frame = [&] {
            frame_limiter.wait(interactive ? game::frame_interval(settings) : 0.0);
            return window.poll_events();
        };
        while (next_frame()) {
            if (trim_models && gfs) {
                render_thread.join();
                gfs->trim_models();
                trim_models = false;
            }
            if (profiled < profiled_frames) {
                const auto t = std::chrono::steady_clock::now();
                std::cout << "frame " << profiled << ": "
                          << 1000.0 * std::chrono::duration<double>(t - frame_began).count() << " ms\n";
                const std::map<std::string, double> totals = Profile::snapshot();
                for (const auto& [name, seconds] : totals) {
                    const double ms = 1000.0 * (seconds - frame_totals[name]);
                    if (ms >= 1.0) {
                        std::cout << "  " << name << ": " << ms << " ms\n";
                    }
                }
                frame_totals = totals;
                frame_began = t;
                ++profiled;
            }
            const auto now = std::chrono::steady_clock::now();
            const float dt = fixed_step ? 1.0f / options.sequence_fps
                                        : frame_pacer.step(std::chrono::duration<float>(now - last).count());
            last = now;
            run_time += dt;
            // Capture runs take only the input their options give (--hold,
            // --menu-clicks): keys typed into the window while it records
            // would change what it records.
            platform::Input held_input = interactive ? window.input() : platform::Input{};
            // Alt+Enter: the whole screen or a window, kept as the options' Fullscreen.
            if (window.fullscreen_toggled() && !fixed_screen) {
                settings.windowed = !settings.windowed;
                apply_screen();
                save_config();
            }
            for (const auto& h : options.held) {
                if (run_time >= h.until) {
                    continue;
                }
                if (run_time >= h.from && run_time - dt < h.from) {
                    h.name.empty() ? held_input.press(h.key) : held_input.press(std::string_view(h.name));
                } else if (run_time >= h.from) {
                    h.name.empty() ? held_input.hold(h.key) : held_input.hold(std::string_view(h.name));
                }
            }
            for (const float t : options.wheel) {
                if (run_time >= t && run_time - dt < t) {
                    held_input.scroll(-1.0f); // Down.
                }
            }
            for (const float t : options.clicks) {
                if (run_time >= t && run_time - dt < t) {
                    held_input.press(platform::MouseButton::Left);
                }
            }
            for (const float t : options.uses) {
                if (run_time >= t && run_time - dt < t) {
                    held_input.press(platform::MouseButton::Right);
                }
            }

            // The developer console (docs/UI.md#console): toggleconsole (`)
            // opens it only with -console, -toconsole or -dev, as the
            // original's, and -console opens it at the start. Open, it takes
            // the keyboard; in the game the mouse too, and the game waits
            // (no main menu behind it, as in the original); over the menu,
            // the mouse works the menu outside it.
            if (console_dialog && !console_started) {
                console_started = true;
                for (const std::string& line : options.console_lines) {
                    console.submit(line);
                }
                if (options.console == 2) {
                    console_dialog->open(session && !menu_open && !creating);
                }
            }
            if (console_dialog && console_dialog->is_open()) {
                const auto [ww, wh] = window.size();
                ui::ConsoleDialog::Input ci;
                ci.text = held_input.text();
                if (!console_entry_typed) {
                    ci.text = *options.console_entry + ci.text; // Until the window takes it (it waits for a drawn frame).
                }
                ci.keys = held_input.typed_names();
                ci.shift = held_input.down("SHIFT");
                ci.ctrl = held_input.down("CTRL");
                ci.alt = held_input.down("ALT");
                ci.x = held_input.mouse_x() * static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                ci.y = held_input.mouse_y() * static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                ci.pressed = held_input.pressed(platform::MouseButton::Left);
                ci.down = held_input.down(platform::MouseButton::Left);
                ci.wheel = held_input.wheel();
                ci.clipboard = [&window] { return window.clipboard_text(); };
                const bool over = console_dialog->contains(ci.x, ci.y) || console_dialog->dragging();
                const ui::ConsoleDialog::Result result = console_dialog->update(ci, wall_clock);
                console_entry_typed = console_entry_typed || !console_dialog->entry().empty();
                for (const std::string& line : result.submitted) {
                    console.submit(line);
                }
                // F1...F12 run their bindings while it is open (gameui.dll 0x10012d00).
                for (const std::string& key : result.function_keys) {
                    if (const std::string command = bindings.command(key); !command.empty()) {
                        console.execute(command, game::Console::Source::Script);
                    }
                }
                held_input = menu_open && !over ? held_input.without_keyboard() : platform::Input{};
            } else if (console_dialog && options.console != 0 && command_pressed(held_input, "toggleconsole")) {
                console_dialog->open(session && !menu_open && !creating);
                held_input = {};
            }
            {
                const bool open = console_dialog && console_dialog->is_open();
                if (open && !console_was_open) {
                    // Opening it closes the game's own windows (client.dll's
                    // vconsole_notify 1).
                    sheet_open = inventory_open = false;
                    if (hotkeys_window && hotkeys_window->is_open()) {
                        hotkeys_window->close();
                        paused = false;
                    }
                }
                if (open != console_was_open) {
                    window.hold_text_input(open);
                }
                console_was_open = open;
                // It pauses the game it opens over, until it closes.
                if (open && session && !menu_open && !creating && !paused) {
                    paused = console_paused = true;
                } else if (!open && console_paused) {
                    paused = console_paused = false;
                }
            }

            const platform::Input& input = held_input;
            // Escape closes a screen; otherwise it opens and closes the main
            // menu over the game (not while talking). Without game data (the
            // test cube) it quits.
            if (input.pressed(platform::Key::Escape)) {
                if (!main_menu) {
                    break;
                }
                if (confirm_dialog && confirm_dialog->is_open()) {
                    confirm_dialog->close();
                    on_confirm = {};
                } else if (options_open && options_dialog && options_dialog->capturing()) {
                    options_dialog->key("ESCAPE"); // Set New Key given up, the options still open.
                } else if (load_open || options_open) {
                    load_open = options_open = false;
                } else if (terminal) {
                    terminal->escape();
                } else if (travel_map && travel_map->is_open()) {
                    travel_map->close();
                } else if (hotkeys_window && hotkeys_window->is_open()) {
                    hotkeys_window->close();
                    paused = false; // unpause.
                } else if (sheet_open || inventory_open) {
                    sheet_open = false;
                    inventory_open = false;
                } else if (player_dead()) {
                    // Dead, before the sign is clicked away: the menu's Dead
                    // form (Reload, Load Game, Main Menu), which stays open.
                    menu_open = true;
                } else if (session && !session->dialogue()) {
                    menu_open = !menu_open;
                }
            }
            // Death: the sign, once; a left click after its MinShowTime
            // closes it and runs its command, "disconnect": the game ends and
            // the main menu is as before one (captured in the original).
            wall_clock += dt;
            if (death_sign) {
                if (!player_dead()) {
                    death_shown = false;
                    death_sign->close();
                } else if (!death_shown) {
                    death_shown = true;
                    if (const auto data = gfs->read("vdata/signs/death.txt")) {
                        const std::string text(reinterpret_cast<const char*>(data->data()), data->size());
                        death_sign->open(ui::SignData::parse(formats::parse_keyvalues(text)), wall_clock);
                    } else {
                        menu_open = true;
                    }
                } else if (death_sign->is_open() && !menu_open && input.pressed(platform::MouseButton::Left) &&
                           death_sign->click(wall_clock)) {
                    end_game();
                    scene = std::make_unique<EmptyScene>();
                    last_save.reset();
                    window.set_title("VTMBRemastered Viewer - " + info.adapter);
                    menu_open = true;
                }
            }
            // The main menu: the mouse lights a button (a sound as it comes
            // over one) and clicks it.
            bool quit = false;
            if (main_menu && menu_open) {
                if (!menu_scene) {
                    render_thread.join();
                    menu_scene = std::make_unique<MenuScene>(*device, *gfs);
                }
                const auto [ww, wh] = window.size();
                float mx = input.mouse_x() * static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                float my = input.mouse_y() * static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                // A click: the mouse's, or the next of --menu-clicks (after a
                // few frames, with --menu-text typed on the first).
                bool clicked = input.pressed(platform::MouseButton::Left);
                std::string typed(input.text());
                if (++menu_frames == 3) {
                    typed += options.menu_text;
                }
                if (!clicked && menu_frames > 3 && menu_click < options.menu_clicks.size()) {
                    mx = options.menu_clicks[menu_click].x * static_cast<float>(device->frame_width()) / 1280.0f;
                    my = options.menu_clicks[menu_click].y * static_cast<float>(device->frame_height()) / 720.0f;
                    clicked = true;
                    ++menu_click;
                }
                main_menu->set_mode(!session        ? ui::MainMenu::Mode::Start
                                    : player_dead() ? ui::MainMenu::Mode::Dead
                                                    : ui::MainMenu::Mode::InGame);
                // A question over it all: OK does what it asked about.
                const bool asking = confirm_dialog && confirm_dialog->is_open();
                if (asking && clicked) {
                    const auto answer = confirm_dialog->click(mx, my);
                    if (answer != ui::ConfirmDialog::Action::None) {
                        confirm_dialog->close();
                        auto then = std::move(on_confirm);
                        on_confirm = {};
                        if (answer == ui::ConfirmDialog::Action::Ok && then) {
                            then();
                        }
                    }
                }
                // Asks first, then does `then` on OK.
                auto ask = [&](const char* token, const char* fallback, std::function<void()> then) {
                    on_confirm = std::move(then);
                    confirm_dialog->open(token, fallback);
                };
                // The options over it: OK keeps what they edited.
                if (options_open && !asking && options_dialog->capturing()) {
                    // Set New Key: the next key or button is the action's.
                    if (const auto pressed = input.pressed_names(); !pressed.empty()) {
                        options_dialog->key(pressed.front());
                    }
                } else if (options_open && !asking) {
                    main_menu->point(-1, -1);
                    options_dialog->point(mx, my, input.down(platform::MouseButton::Left));
                    if (input.wheel() != 0) {
                        options_dialog->scroll(input.wheel() > 0 ? -1 : 1);
                    }
                    if (clicked) {
                        switch (options_dialog->click(mx, my)) {
                        case ui::OptionsDialog::Action::Ok: {
                            const game::Settings before = settings;
                            settings = options_dialog->settings();
                            bindings = options_dialog->bindings();
                            // The window moves only if its options did (not
                            // back over a size dragged since).
                            if (settings.resolution != before.resolution || settings.windowed != before.windowed) {
                                apply_screen();
                            }
                            apply_settings();
                            save_config();
                            options_open = false;
                            break;
                        }
                        case ui::OptionsDialog::Action::Cancel:
                            options_open = false;
                            break;
                        case ui::OptionsDialog::Action::None:
                            break;
                        }
                    }
                }
                // The load (or save) menu over it: its list and buttons take
                // the mouse; a new save's name takes the keyboard.
                window.set_text_input(load_open && load_dialog->new_save_selected());
                if (load_open && !asking) {
                    main_menu->point(-1, -1);
                    load_dialog->type(typed, input.pressed(platform::Key::Backspace));
                    load_dialog->point(mx, my, input.down(platform::MouseButton::Left));
                    if (input.wheel() != 0) {
                        load_dialog->scroll(input.wheel() > 0 ? -1 : 1);
                    }
                    if (clicked) {
                        const auto now_click = std::chrono::steady_clock::now();
                        const bool double_click = now_click - last_click < std::chrono::milliseconds(400);
                        last_click = now_click;
                        switch (load_dialog->click(mx, my, double_click)) {
                        case ui::LoadDialog::Action::Load: {
                            const std::filesystem::path path = load_dialog->selected()->path;
                            auto load_it = [&, path]() {
                                load_open = false;
                                menu_open = false;
                                try {
                                    load_game(path);
                                } catch (const std::exception& e) {
                                    std::cout << "cannot load " << path.filename().string() << ": " << e.what() << "\n";
                                    menu_open = true;
                                }
                            };
                            if (session) {
                                ask("GameUI_ConfirmProgress", "Are you sure?\nAll progress since last save will be lost!", load_it);
                            } else {
                                load_it();
                            }
                            break;
                        }
                        case ui::LoadDialog::Action::Save: {
                            if (!session) {
                                break;
                            }
                            // A new save named as typed (else after the map),
                            // or one overwritten under its own name.
                            auto save_it = [&](std::filesystem::path path, std::string title) {
                                write_save(path, title);
                                load_open = false;
                                menu_open = false;
                            };
                            if (load_dialog->new_save_selected()) {
                                std::string name = load_dialog->new_name();
                                if (name.empty()) {
                                    const auto it = map_titles.find(session->map());
                                    name = it != map_titles.end() ? it->second : session->map();
                                }
                                save_it(game::new_save_path(user_saves), name);
                            } else if (const game::SaveSummary* s = load_dialog->selected()) {
                                ask("GameUI_ConfirmOverwrite", "Are you sure you want to overwrite?",
                                    [save_it, path = s->path, name = s->name]() { save_it(path, name); });
                            }
                            break;
                        }
                        case ui::LoadDialog::Action::Delete: {
                            const game::SaveSummary* s = load_dialog->selected();
                            if (!s || !s->openbl) {
                                break;
                            }
                            ask("GameUI_ConfirmDelete", "Are you sure you want to delete?", [&, path = s->path]() {
                                std::error_code ec;
                                std::filesystem::remove(path, ec);
                                const bool saving = load_dialog->mode() == ui::LoadDialog::Mode::Save;
                                load_dialog->open(saving ? game::list_saves(user_saves, map_titles)
                                                         : game::list_saves({save_dir, user_saves}, shared_saves, map_titles),
                                                  load_dialog->mode());
                            });
                            break;
                        }
                        case ui::LoadDialog::Action::Cancel:
                            load_open = false;
                            break;
                        case ui::LoadDialog::Action::None:
                            break;
                        }
                    }
                }
                const auto before = main_menu->hovered();
                const auto over = load_open || options_open || asking ? std::nullopt
                                  : options.point ? main_menu->point(options.point->x, options.point->y)
                                                  : main_menu->point(mx, my);
                if (over && over != before) {
                    play_ui("interface/mm_cursor_over.wav");
                }
                if (clicked && over) {
                    play_ui("interface/mm_click_on.wav");
                    using B = ui::MainMenu::Button;
                    switch (*over) {
                    case B::Continue:
                        menu_open = false;
                        break;
                    case B::NewGame:
                        if (session) {
                            ask("GameUI_ConfirmProgress", "Are you sure?\nAll progress since last save will be lost!",
                                [&]() { begin_new_game(); });
                        } else {
                            begin_new_game();
                        }
                        break;
                    case B::Reload:
                        ask("GameUI_ConfirmReload", "Are you sure?", [&]() {
                            if (last_save) {
                                load_game(*last_save);
                            } else if (session) {
                                start_map(std::string(session->map()));
                            }
                            menu_open = false;
                        });
                        break;
                    case B::MainMenu:
                        // The game ends; the menu stays, as before one.
                        ask("GameUI_ConfirmProgress", "Are you sure?\nAll progress since last save will be lost!", [&]() {
                            end_game();
                            scene = std::make_unique<EmptyScene>();
                            last_save.reset();
                            window.set_title("VTMBRemastered Viewer - " + info.adapter);
                        });
                        break;
                    case B::Quit:
                        ask("GameUI_ConfirmQuit", "Are you sure you want to quit?", [&]() { quit_requested = true; });
                        break;
                    case B::SaveGame:
                        load_dialog->open(game::list_saves(user_saves, map_titles), ui::LoadDialog::Mode::Save);
                        load_open = true;
                        break;
                    case B::Options:
                        options_dialog->open(settings, bindings);
                        options_open = true;
                        break;
                    case B::LoadGame:
                        load_dialog->open(game::list_saves({save_dir, user_saves}, shared_saves, map_titles));
                        load_open = true;
                        std::cout << "load menu: " << load_dialog->saves().size() << " saves in " << save_dir.string() << "\n";
                        break;
                    default:
                        std::cout << "main menu: not yet\n";
                        break;
                    }
                }
            }
            if (quit || quit_requested) {
                break;
            }
            if (!menu_open && !creating) {
                // A save's name is typed only in the save menu; a computer's
                // commands into its terminal.
                window.set_text_input(terminal != nullptr);
            }
            // Character creation: the wizard's pop-ups take the mouse and the
            // number keys; then the sheet, its name typed in.
            if (creating && sheet) {
                const auto [ww, wh] = window.size();
                float mx = input.mouse_x() * static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                float my = input.mouse_y() * static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                // --menu-clicks work the sheet too (screenshot runs), one every
                // few frames once the wizard is done.
                bool sheet_clicked = input.pressed(platform::MouseButton::Left);
                if (!wizard && creation && creation_click < options.menu_clicks.size() && ++creation_frames % 4 == 0) {
                    mx = options.menu_clicks[creation_click].x * static_cast<float>(device->frame_width()) / 1280.0f;
                    my = options.menu_clicks[creation_click].y * static_cast<float>(device->frame_height()) / 720.0f;
                    sheet_clicked = true;
                    ++creation_click;
                }
                if (wizard) {
                    std::optional<std::size_t> pick;
                    if (input.pressed(platform::MouseButton::Left)) {
                        pick = wizard_screen->click(*wizard, mx, my);
                    }
                    const platform::Key numbers[] = {platform::Key::Num1, platform::Key::Num2, platform::Key::Num3,
                                                     platform::Key::Num4, platform::Key::Num5};
                    for (int n = 0; n < 5 && !pick; ++n) {
                        if (input.pressed(numbers[n])) {
                            pick = wizard_screen->key(*wizard, n + 1);
                        }
                    }
                    if (pick) {
                        wizard->choose(*pick, wizard_screen->ticked());
                        wizard_screen->next();
                        after_answer();
                    }
                } else if (creation) {
                    sheet->point(mx, my);
                    if (options.point) {
                        sheet->point(options.point->x, options.point->y);
                    }
                    if (sheet_clicked) {
                        if (sheet->clicks(mx, my)) {
                            play_ui("interface/bubble_click_on.wav");
                            sheet_button_held = true;
                        }
                        switch (sheet->click(mx, my)) {
                        case ui::CharacterSheet::Action::Accept:
                            accept_creation();
                            break;
                        case ui::CharacterSheet::Action::Cancel:
                            open_wizard("Misc_Popup_WarnCancel");
                            break;
                        case ui::CharacterSheet::Action::ResetStats:
                            open_wizard("Misc_Popup_WarnResetStats");
                            break;
                        case ui::CharacterSheet::Action::AutoSpend:
                            // The clan's CharGen_AutoLevel_Template spends the
                            // points (the original's "vautolvl <template> -1",
                            // client.dll 0x101812f5).
                            if (const formats::LevelingTemplate* t = creation->chargen_template()) {
                                creation->auto_level(*t);
                            }
                            break;
                        case ui::CharacterSheet::Action::AutoLevel:
                            creation->set_autolevel(!creation->autolevel());
                            break;
                        case ui::CharacterSheet::Action::None:
                            break;
                        }
                    }
                    if (sheet) {
                        window.set_text_input(sheet->typing_name);
                        sheet->type(input.text(), input.pressed(platform::Key::Backspace), input.pressed(platform::Key::Enter));
                    }
                }
            }
            // The menu's music, while it is up (again when it ends).
            if (menu_open && menu_scene && !session && !mixer.playing(music)) {
                std::string path = menu_scene->music();
                if (const auto data = gfs->read("sound/" + path)) {
                    try {
                        music = mixer.play(path.ends_with(".mp3") ? formats::decode_mp3(*data) : formats::decode_wav(*data));
                    } catch (const std::exception& e) {
                        std::cout << path << ": " << e.what() << "\n";
                    }
                }
            } else if ((!menu_open || session) && music) {
                mixer.stop(music);
                music = 0;
            }
            // Signs (docs/scripting/signs.md): the window opens and closes
            // as the world asks (SignUI's message), pausing the game if the
            // sign says. A left click closes one that pauses the game (or
            // whose Rules say so) once shown its MinShowTime, swallowed
            // (client.dll's Key_Event, 0x10061450); while the game runs, a
            // game_sign with spawnflag 1 closes on attack, a prop_sign on any
            // button (OpenBL's: any key or mouse button but Escape and the
            // wheel, for the original's bound buttons). Closing unpauses and
            // ends the player's use of the sign (player_stopuse).
            if (sign_window && !session) {
                sign_window->close();
                sign_entity = sim::kNoEntity;
            }
            if (sign_window && session && !menu_open) {
                sim::World& world = session->world();
                for (sim::World::SignRequest& r : world.take_sign_requests()) {
                    if (r.show) {
                        ui::SignData data;
                        if (const auto bytes = gfs->read(formats::normalize_game_path(r.file))) {
                            data = ui::SignData::parse(formats::parse_keyvalues(
                                std::string_view(reinterpret_cast<const char*>(bytes->data()), bytes->size())));
                        } else {
                            std::cout << "sign " << r.file << ": not found\n";
                        }
                        sign_window->open(std::move(data), wall_clock, r.fade, 0.5f, r.pause);
                        sign_entity = r.sign;
                        sign_attack_after = r.close_on_attack_after;
                        sign_any_press = r.close_on_press;
                        if (r.pause && !paused) {
                            paused = sign_paused = true; // setpause.
                        }
                    } else if (r.sign == sign_entity) {
                        sign_window->close(wall_clock, r.fade);
                        sign_entity = sim::kNoEntity;
                        if (sign_paused) {
                            paused = sign_paused = false; // unpause.
                        }
                    }
                }
                if (sign_window->is_open()) {
                    bool closing = input.pressed(platform::MouseButton::Left) && sign_window->click(wall_clock);
                    if (!closing && !paused) {
                        const double shown = wall_clock - sign_window->opened_at();
                        closing = sign_attack_after && shown >= *sign_attack_after &&
                                  input.pressed(platform::MouseButton::Left);
                        for (const std::string& name : input.pressed_names()) {
                            closing = closing || (sign_any_press && name != "ESCAPE" && !name.starts_with("MWHEEL"));
                        }
                    }
                    if (closing) {
                        sign_window->close(wall_clock);
                        if (sign_paused) {
                            paused = sign_paused = false; // unpause.
                        }
                        world.stop_sign_use();
                        if (const std::string& command = sign_window->data().client_command; !command.empty()) {
                            std::cout << "sign command not run: " << command << "\n";
                        }
                    }
                }
            }
            // The inventory: I opens and closes it; the mouse works its
            // arrows, tiles and Exit.
            // Barter a dialogue line opened (npc.StartBarter): the vendor named
            // as the NPC, over the conversation.
            if (session && !menu_open) {
                sim::World& world = session->world();
                // --computer: that computer used once, as the map starts.
                if (options.computer && !computer_used && world.player()) {
                    for (const sim::EntityId id : world.find(*options.computer)) {
                        world.fire_input(id, "Use", {}, world.player()->id(), sim::kNoEntity);
                    }
                    computer_used = true;
                }
                if (const auto request = world.take_terminal_request(); request && !terminal) {
                    const sim::Entity* computer = world.entity(*request);
                    const std::string file = computer ? std::string(computer->value("hack_file")) : std::string();
                    formats::TerminalDefinition def;
                    if (const auto data = gfs->read(formats::normalize_game_path(file))) {
                        def = formats::parse_terminal(formats::parse_keyvalues(
                            std::string_view(reinterpret_cast<const char*>(data->data()), data->size()),
                            formats::KvOptions{.escaped_quotes = true}));
                    }
                    std::vector<std::string> strings;
                    if (const sim::Rules* rules = world.rules()) {
                        if (const auto it = rules->name_tables.find("Hacking_Strings"); it != rules->name_tables.end()) {
                            strings = it->second;
                        }
                    }
                    // The prompt's name: Source's player name (the user's).
                    const char* user = std::getenv("USERNAME");
                    game::TerminalHooks hooks;
                    hooks.test = [&](std::string_view e) { return session->scripts().test(e).value_or(false); };
                    hooks.run = [&](std::string_view statement) { session->scripts().exec(statement); };
                    const sim::EntityId id = *request;
                    hooks.trigger = [&, id](int n) {
                        if (sim::Entity* e = session->world().entity(id)) {
                            const sim::Player* pl = session->world().player();
                            e->fire_output(session->world(), "OnTrigger" + std::to_string(n), pl ? pl->id() : sim::kNoEntity);
                        }
                    };
                    hooks.hacking = [&]() {
                        const sim::Player* pl = session->world().player();
                        return pl && pl->character() ? pl->character()->trait("Hacking").value_or(0) : 0;
                    };
                    // As long as picking a lock (CBaseVampireSkillEntity, 0x1020aea0).
                    hooks.hack_seconds = [&](int skill) {
                        const sim::Player* pl = session->world().player();
                        const float rate = pl && pl->character() ? sim::celerity_rate(*pl->character()) : 1.0f;
                        return std::max(0.0, (5.0 - 0.25 * skill) / std::max(rate, 0.01f));
                    };
                    const bool keypad = computer && computer->classname() == "prop_keypad";
                    if (keypad) {
                        // Its code right: OnCorrectPassword, and done with; wrong: OnIncorrectPassword.
                        hooks.correct = [&, id]() {
                            sim::World& w = session->world();
                            if (sim::Entity* e = w.entity(id)) {
                                e->fire_output(w, "OnCorrectPassword", w.player() ? w.player()->id() : sim::kNoEntity);
                                w.fire_input(id, "Solved", {}, sim::kNoEntity, sim::kNoEntity);
                            }
                        };
                        hooks.incorrect = [&, id]() {
                            sim::World& w = session->world();
                            if (sim::Entity* e = w.entity(id)) {
                                e->fire_output(w, "OnIncorrectPassword", w.player() ? w.player()->id() : sim::kNoEntity);
                            }
                        };
                        const std::string heading = keypad_title(*computer);
                        terminal = std::make_unique<game::Terminal>(
                            heading, std::string(computer->value("passcode")), std::move(strings),
                            static_cast<int>(computer->number("textcolumns", 20)),
                            static_cast<int>(computer->number("textrows", 6)),
                            static_cast<int>(computer->number("difficulty")), std::move(hooks));
                    } else {
                        terminal = std::make_unique<game::Terminal>(
                            std::move(def), std::move(strings), user && *user ? user : "player",
                            computer ? static_cast<int>(computer->number("textcolumns", 36)) : 36,
                            computer ? static_cast<int>(computer->number("textrows", 24)) : 24,
                            computer ? static_cast<int>(computer->number("difficulty")) : 0, std::move(hooks));
                    }
                    terminal_keypad = keypad;
                    terminal_entity = id;
                    // What it was told before (docs/scripting/computers.md#kept-between-uses).
                    terminal->restore(game::kept_terminal_state(world, id));
                    std::cout << "computer: " << file << std::endl;
                    // Sitting down to it: its sound group's "access".
                    if (computer && !computer->value("soundgroup").empty()) {
                        const std::string path =
                            "usable/computers/" + std::string(computer->value("soundgroup")) + "/access.wav";
                        if (world.sound_file(path)) { // (Ten keypads name a group that has no sounds.)
                            world.stop_sound(terminal_sound);
                            terminal_sound = world.play_sound(id, path);
                        }
                    }
                }
                if (terminal) {
                    // A keypad's key (CPropKeypad: pad_keystroke_1.wav).
                    if (terminal_keypad && !input.text().empty() && world.player()) {
                        world.play_sound(terminal_entity, "environmental/electronic/pad_keystroke_1.wav");
                    }
                    terminal->type(input.text());
                    if (input.pressed(platform::Key::Enter)) {
                        terminal->enter();
                    }
                    if (input.pressed(platform::Key::Backspace)) {
                        terminal->backspace();
                    }
                    if (input.down(platform::Key::Ctrl) && input.pressed(platform::Key::C)) {
                        terminal->ctrl_c();
                    }
                    terminal->advance(std::min(dt, 0.1f));
                    // Its sounds (sound/usable/computers/<soundgroup>/), one
                    // at a time: the frame's last has the channel.
                    if (const sim::Entity* e = world.entity(terminal_entity); e && !e->value("soundgroup").empty()) {
                        const std::vector<game::TerminalSound> sounds = terminal->take_sounds();
                        if (!sounds.empty() && sounds.back() == game::TerminalSound::Quiet) {
                            world.stop_sound(terminal_sound); // A hack done: its typing stops.
                            terminal_sound = 0;
                        } else if (!sounds.empty()) {
                            static constexpr const char* kFiles[] = {"typing", "error", "accept"};
                            const std::string path = "usable/computers/" + std::string(e->value("soundgroup")) + "/" +
                                                     kFiles[static_cast<std::size_t>(sounds.back())] + ".wav";
                            world.stop_sound(terminal_sound);
                            terminal_sound = world.sound_file(path) ? world.play_sound(terminal_entity, path) : 0;
                        }
                    }
                    if (terminal->closed()) {
                        // (OpenBL: nothing of it plays on after the player has left.)
                        world.stop_sound(terminal_sound);
                        terminal_sound = 0;
                        game::keep_terminal_state(world, terminal_entity, terminal->state());
                        if (sim::Entity* e = world.entity(terminal_entity)) {
                            const sim::Player* pl = world.player();
                            e->fire_output(world, "OnUseEnd", pl ? pl->id() : sim::kNoEntity);
                        }
                        terminal.reset();
                        terminal_entity = sim::kNoEntity;
                    }
                }
                if (scene) {
                    scene->set_at_computer(terminal && terminal_font.has_value());
                }
                // The computers' screens.
                terminal_clock += std::min(dt, 0.1f);
                if (terminal_font && scene) {
                    if (computer_screens_map != session->map() || computer_screens_scene != scene.get()) {
                        // A new map: its computers, each with its terminal's saver.
                        computer_screens_map = session->map();
                        computer_screens_scene = scene.get();
                        computer_screens.clear();
                        for (sim::EntityId id = 0; id < world.entity_count(); ++id) {
                            const sim::Entity* e = world.entity(id);
                            if (!e || (e->classname() != "prop_hacking" && e->classname() != "prop_keypad")) {
                                continue;
                            }
                            ComputerScreen screen;
                            if (e->classname() == "prop_keypad") {
                                screen.keypad = true;
                                screen.title = keypad_title(*e);
                                screen.columns = static_cast<int>(e->number("textcolumns", 20));
                                screen.rows = static_cast<int>(e->number("textrows", 6));
                                screen.scheme = static_cast<int>(e->number("colorscheme"));
                                computer_screens.emplace(id, std::move(screen));
                                continue;
                            }
                            if (const auto data = gfs->read(formats::normalize_game_path(e->value("hack_file")))) {
                                screen.saver = formats::parse_terminal(
                                                   formats::parse_keyvalues(
                                                       std::string_view(reinterpret_cast<const char*>(data->data()),
                                                                        data->size()),
                                                       formats::KvOptions{.escaped_quotes = true}))
                                                   .screen_saver;
                            }
                            screen.columns = static_cast<int>(e->number("textcolumns", 36));
                            screen.rows = static_cast<int>(e->number("textrows", 24));
                            screen.scheme = static_cast<int>(e->number("colorscheme"));
                            screen.delay = std::max(e->number("ss_delay", 2.0f), 0.1f);
                            screen.start = std::max(e->number("ss_start"), 0.0f);
                            computer_screens.emplace(id, std::move(screen));
                        }
                        terminal_shown.clear();
                    }
                    for (auto& [id, screen] : computer_screens) {
                        if (screen.keypad) {
                            // A keypad's screen (CPropKeypad 0x1021df90): its
                            // title and its code's row, drawn a second after
                            // it spawns (OpenBL: at once), as its use goes,
                            // and as its use left it (no saver).
                            const game::TerminalDisplay display = [&]() {
                                if (terminal && id == terminal_entity) {
                                    screen.last = terminal->display();
                                    return *screen.last;
                                }
                                if (screen.last) {
                                    return *screen.last;
                                }
                                game::Terminal idle(screen.title, {}, strings_of(world), screen.columns, screen.rows, 0, {});
                                idle.restore(game::kept_terminal_state(world, id));
                                return idle.display();
                            }();
                            const bool cursor = std::fmod(terminal_clock, 2.0 * game::kTerminalBlink) < game::kTerminalBlink;
                            const std::string key = screen_key(display, cursor);
                            if (key != screen.shown) {
                                screen.shown = key;
                                scene->set_screen(id, game::paint_terminal(display, *terminal_font, screen.scheme, cursor),
                                                  game::kTerminalTexture);
                            }
                            continue;
                        }
                        if (terminal && !terminal_keypad && id == terminal_entity) {
                            // In use: its terminal, the cursor blinking.
                            const game::TerminalDisplay display = terminal->display();
                            const bool cursor = std::fmod(terminal_clock, 2.0 * game::kTerminalBlink) < game::kTerminalBlink;
                            std::string key = screen_key(display, cursor);
                            if (key != terminal_shown) {
                                terminal_shown = std::move(key);
                                scene->set_screen(id, game::paint_terminal(display, *terminal_font, screen.scheme, cursor),
                                                  game::kTerminalTexture);
                            }
                            // Left, its last screen stays until the saver starts.
                            screen.next = terminal_clock + screen.start;
                            screen.painted = true;
                        } else if (!screen.painted || terminal_clock >= screen.next) {
                            // Idle: the saver's text somewhere else (0x1021a740).
                            std::uniform_real_distribution<float> unit(0.0f, 0.9999f);
                            const float u = unit(saver_rng), v = unit(saver_rng);
                            const bool inverse = unit(saver_rng) < 0.5f;
                            scene->set_screen(id,
                                              game::paint_terminal(game::Terminal::screen_saver(screen.saver, screen.columns,
                                                                                               screen.rows, u, v, inverse),
                                                                   *terminal_font, screen.scheme, false),
                                              game::kTerminalTexture);
                            screen.next = terminal_clock + screen.delay;
                            screen.painted = true;
                            if (id == terminal_entity) {
                                terminal_shown.clear();
                            }
                        }
                    }
                }
            }
            if (inventory && session && !menu_open) {
                if (const auto request = session->world().take_map_screen_request(); request && travel_map) {
                    travel_map->open(request->sewer, request->open, session->map());
                }
                if (travel_map && travel_map->is_open() && !menu_open) {
                    const auto [ww, wh] = window.size();
                    const float mx = input.mouse_x() * static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                    const float my = input.mouse_y() * static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                    float px = mx, py = my;
                    bool pressed = input.pressed(platform::MouseButton::Left);
                    // --menu-clicks work it too (screenshot runs).
                    if (creation_click < options.menu_clicks.size() && ++creation_frames % 4 == 0) {
                        px = options.menu_clicks[creation_click].x * static_cast<float>(device->frame_width()) / 1280.0f;
                        py = options.menu_clicks[creation_click].y * static_cast<float>(device->frame_height()) / 720.0f;
                        pressed = true;
                        ++creation_click;
                    }
                    travel_map->point(px, py);
                    if (pressed) {
                        if (const auto picked = travel_map->click(px, py)) {
                            const game::TravelTransition t = game::travel_transition(travel_map->sewer(), *picked);
                            std::cout << "travel to " << t.map << "\n";
                            session->world().map_transition(t.landmark, t.trigger, t.map);
                            travel_map->close();
                        }
                    }
                }
                if (const auto barter = session->world().take_barter_request()) {
                    const sim::Entity* npc = session->world().entity(barter->npc);
                    if (const formats::Vendor* v = npc ? session->rules().vendor(npc->targetname()) : nullptr) {
                        inventory->open_shop(*v, barter->stage, barter->vendor_state, session->world(), barter->npc,
                                             barter->restrict_flags);
                        if (scene) {
                            scene->holster_command(true); // client.dll 0x1016ef73
                        }
                        inventory_open = true;
                        sheet_open = false;
                    } else {
                        std::cout << "barter: no vendor named " << (npc ? npc->targetname() : "?") << "\n";
                    }
                }
                // A container opened: its loot screen (docs/scripting/containers.md).
                if (const auto box = session->world().take_loot_request()) {
                    inventory->open_loot(session->world(), *box);
                    if (scene) {
                        scene->holster_command(true); // client.dll 0x1016f0f5
                    }
                    inventory_open = true;
                    sheet_open = false;
                }
                if (!inventory_open) {
                    // Closed: the weapon the window put away given back
                    // (client.dll 0x1016f302, inven_holster).
                    if (scene && (inventory->shopping() || inventory->looting())) {
                        scene->holster_command(false);
                    }
                    inventory->close_shop();
                    if (inventory->looting()) {
                        sim::World& w = session->world();
                        if (sim::Entity* e = w.entity(inventory->loot_container())) {
                            e->close_container(w, w.player() ? w.player()->id() : sim::kNoEntity);
                        }
                        inventory->close_loot();
                    }
                }
            }
            // The inventory (slot6, I): not while a character is made (see the
            // character screen below).
            if (inventory && session && !menu_open && !creating && !terminal &&
                (!session->dialogue() || inventory->shopping()) && session->world().player() &&
                session->world().player()->character()) {
                if (command_pressed(input, "slot6") && !inventory->shopping()) {
                    inventory_open = !inventory_open;
                    sheet_open = false;
                }
                const auto [ww, wh] = window.size();
                const float sx = static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                const float sy = static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                inventory->point(input.mouse_x() * sx, input.mouse_y() * sy);
                if (inventory_open && input.wheel() != 0) {
                    inventory->scroll(input.wheel());
                }
                if (inventory_open && input.pressed(platform::MouseButton::Left)) {
                    if (inventory->click(*session->world().player()->character(), input.mouse_x() * sx,
                                         input.mouse_y() * sy)) {
                        inventory_open = false;
                    }
                    if (const auto request = inventory->take_request(); request && scene) {
                        scene->inventory_action(request->first, request->second);
                    }
                    for (const std::string& sound : inventory->take_sounds()) {
                        session->world().play_sound(session->world().player()->id(), sound);
                    }
                }
            }
            // The Hotkeys window (showhotkeys, K; VHotkeysUI, client.dll
            // 0x10184360): a toggle, not while a sign is read; it closes the
            // other game windows and pauses the game until it closes. Accept
            // writes the keys (sethotkeys).
            if (hotkeys_window && session && !menu_open && !creating && !session->dialogue() && !terminal &&
                session->world().player() && session->world().player()->character()) {
                sim::Character& hc = *session->world().player()->character();
                if (command_pressed(input, "showhotkeys")) {
                    if (hotkeys_window->is_open()) {
                        hotkeys_window->close();
                        paused = false;
                    } else if (!death_sign->is_open() && !(sign_window && sign_window->is_open())) {
                        inventory_open = sheet_open = false;
                        if (travel_map) {
                            travel_map->close();
                        }
                        const auto [melee, ranged] = scene->hotkey_weapons();
                        hotkeys_window->open(hc, melee, ranged);
                        paused = true; // setpause.
                    }
                }
                if (hotkeys_window->is_open() && input.pressed(platform::MouseButton::Left)) {
                    const auto [ww, wh] = window.size();
                    const float sx = static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                    const float sy = static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                    const auto action = hotkeys_window->click(input.mouse_x() * sx, input.mouse_y() * sy);
                    if (action == ui::HotkeysWindow::Action::Accept) {
                        hc.hotkeys = hotkeys_window->keys();
                    }
                    if (action != ui::HotkeysWindow::Action::None) {
                        hotkeys_window->close();
                        paused = false;
                    }
                }
            }
            // The hotkeys, keys 1 to 0 (vhotkey #1 .. #10): not in a
            // conversation (the client's check, 0x10052ed0).
            if (scene && session && !menu_open && !creating && !session->dialogue() && !terminal &&
                !(hotkeys_window && hotkeys_window->is_open())) {
                for (int n = 1; n <= 10; ++n) {
                    if (command_pressed(input, "vhotkey #" + std::to_string(n))) {
                        scene->run_hotkey(n - 1);
                    }
                }
            }
            // The character screen: C opens and closes it, L opens its quest
            // log; the mouse picks its tabs. Not while a character is made:
            // creation's panel and its pop-ups have the keys, so no binding
            // runs. (+chareditor and +questlog, client.dll 0x10173520 and
            // 0x10173570, do not check: either would put the panel back in
            // its in-game mode, [panel+0x274] = 0, where createplayer set 1.)
            if (sheet && session && !menu_open && !creating && !session->dialogue() && !terminal) {
                const bool editor = command_pressed(input, "+chareditor"), log = command_pressed(input, "+questlog");
                if (editor || log) {
                    inventory_open = false;
                }
                if (editor) {
                    sheet_open = !sheet_open || sheet->tab != ui::CharacterSheet::Tab::Sheet;
                    sheet->tab = ui::CharacterSheet::Tab::Sheet;
                } else if (log) {
                    sheet_open = !sheet_open || sheet->tab != ui::CharacterSheet::Tab::QuestLog;
                    sheet->tab = ui::CharacterSheet::Tab::QuestLog;
                }
                if (sheet_open) {
                    const auto [ww, wh] = window.size();
                    const float sx = static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                    const float sy = static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                    sheet->point(input.mouse_x() * sx, input.mouse_y() * sy);
                    if (options.point) {
                        sheet->point(options.point->x, options.point->y);
                    }
                    // Spending experience on the player's character.
                    sim::Character* pc = session->world().player() ? session->world().player()->character() : nullptr;
                    if (pc && (!advancement || &advancement->character() != pc)) {
                        advancement = std::make_unique<sim::Advancement>(*pc);
                    }
                    sheet->advancement = pc ? advancement.get() : nullptr;
                    // --sheet-clicks: one a frame, once the sheet has been drawn.
                    std::optional<glm::vec2> at;
                    if (input.pressed(platform::MouseButton::Left)) {
                        at = glm::vec2(input.mouse_x() * sx, input.mouse_y() * sy);
                    } else if (sheet_drawn && sheet_click < options.sheet_clicks.size()) {
                        at = glm::vec2(options.sheet_clicks[sheet_click].x * static_cast<float>(device->frame_width()) / 1280.0f,
                                       options.sheet_clicks[sheet_click].y * static_cast<float>(device->frame_height()) / 720.0f);
                        ++sheet_click;
                    }
                    if (at) {
                        if (sheet->clicks(at->x, at->y)) {
                            play_ui("interface/bubble_click_on.wav");
                            sheet_button_held = true;
                        }
                        switch (sheet->click(at->x, at->y)) {
                        case ui::CharacterSheet::Action::Cancel:
                            if (advancement) {
                                advancement->cancel();
                            }
                            sheet_open = false;
                            break;
                        case ui::CharacterSheet::Action::Accept:
                            if (advancement) {
                                advancement->accept();
                            }
                            sheet_open = false;
                            break;
                        case ui::CharacterSheet::Action::AutoLevel:
                            if (advancement) {
                                advancement->set_autolevel(!advancement->autolevel);
                            }
                            break;
                        default:
                            if (const auto tab = sheet->tab_at(at->x, at->y)) {
                                sheet->tab = *tab;
                            }
                            break;
                        }
                    }
                }
            }
            // The button comes up, wherever the mouse is now and whether or
            // not its press closed the screen (vgui's OnMouseReleased
            // deselects it all the same).
            if (sheet_button_held && !input.down(platform::MouseButton::Left)) {
                play_ui("interface/bubble_click_off.wav");
                sheet_button_held = false;
            }
            if (!sheet_open && advancement) {
                advancement.reset(); // The raises are kept.
                if (sheet) {
                    sheet->advancement = nullptr;
                }
            }
            // The pointer: shown while a menu or screen is up (the main menu,
            // creation, the character sheet, the inventory and barter), as the
            // original; hidden in the game, where the mouse turns the view (and
            // held, so turning does not stop at the screen's edge). Flying,
            // the right button turns it.
            const bool travelling = (travel_map && travel_map->is_open()) || terminal;
            const bool screen_up = menu_open || creating || sheet_open || inventory_open || travelling ||
                                   (hotkeys_window && hotkeys_window->is_open()) ||
                                   (console_dialog && console_dialog->is_open());
            const bool hide_pointer = interactive && !screen_up && (scene->walking() || input.down(platform::MouseButton::Right));
            if (hide_pointer != looking) {
                looking = hide_pointer;
                window.set_relative_mouse(looking);
            }
            // Text being typed (a computer's terminal, a save's name, the new
            // character's name) is not the viewer's keys: a "p" or "v" in a
            // password would pause the scene's clock or stop the walking.
            const bool typing = terminal || (menu_open && load_open && load_dialog && load_dialog->new_save_selected()) ||
                                (creating && sheet && sheet->typing_name);
            if (!typing && input.pressed(platform::Key::P)) {
                paused = !paused;
            }
            // The game's clock stops while the menu is up; the menu has its own.
            if (menu_open || creating) {
                menu_clock += dt;
            } else if (!paused) {
                // At most a tenth of a second a frame, as the original's
                // Host_FilterTime keeps host_frametime (engine.dll 0x2008ba30:
                // within 0.001 and 0.1 s, times its scale): a hitch, or the
                // first frame after a map's load, does not run the world on
                // by the time it took.
                scene_clock += std::min(dt, 0.1f);
            }
            if (!typing && input.pressed(platform::Key::V)) {
                scene->set_walking(!scene->walking(), camera);
            }
            if (new_game_frames > 0 && --new_game_frames == 0) {
                loading_screen->close();
                start_creation();
            }
            if (scene->map_changed() && loading_screen && !loading_shown) {
                // A level change: first a frame of the loading screen, a tip
                // for the story so far and the player's clan.
                loading_shown = true;
                int story = 0;
                if (const auto v = session->scripts().eval("G.Story_State")) {
                    story = std::atoi(v->c_str());
                }
                const sim::Player* p = session->world().player();
                const std::string clan =
                    p && p->character() ? "Player_" + std::string(sim::clan_name(p->character()->current("Clan"))) : "";
                loading_screen->open(game::pick_loading_tip(loading_tips, story, clan, tip_rng));
                loading_screen->set_progress(0.5f);
            } else if (scene->map_changed()) {
                loading_shown = false;
                if (sign_window) {
                    sign_window->close();
                    sign_entity = sim::kNoEntity;
                    if (sign_paused) {
                        paused = sign_paused = false;
                    }
                }
                if (loading_screen) {
                    loading_screen->close();
                }
                // A level change: draw the next map, the camera where the player arrived.
                const bool walking = scene->walking();
                const bool third_person = scene->third_person();
                render_thread.join();
                scene.reset();
                shot_camera.reset();
                faces.clear();
                face_dispositions.clear();
                resting_faces.clear();
                world_voiced.clear();
                auto map = std::make_unique<MapScene>(*device, *gfs, *session, options, false, map_cubemap_size());
                map->follow_player(camera, walking);
                map->set_third_person(third_person);
                camera.render_from.reset();
                scene = std::move(map);
                profiled = 0; // The frame profile starts again with the new map (its frame 0 the load's).
                trim_models = true;
                title = "VTMBRemastered Viewer - " + session->map();
                window.set_title(title);
                std::cout << "level change to " << session->map() << "\n";
                hud->message("Entering " + session->map() + "\n", hud_clock);
            }
            // In a conversation: number keys pick a reply (1 also continues a line
            // with none), the left mouse button shows or hides the NPC's line;
            // the player and the camera stay put.
            game::Dialogue* talk = session ? session->dialogue() : nullptr;
            Profile::Lap sound_lap;
            mixer.update();
            // What the player sends the client each update, which hands it to
            // the engine's sound (client.dll 0x100a6450: SetRoomType and
            // SetPlayerDSP): dsp_room from its room type, dsp_player from its
            // state (Player::room_dsp, player_dsp). Under water to the eyes,
            // dsp_water's preset too.
            {
                const sim::Player* p = session && scene ? session->world().player() : nullptr;
                mixer.set_underwater(p && p->water_level() > 2);
                mixer.set_room_dsp(p ? p->room_dsp(session->world()) : 0);
                mixer.set_player_dsp(p ? p->player_dsp(session->world()) : 0);
            }
            if (world_sounds) {
                // Heard from where the picture is drawn from; Source's +y is left.
                const float yaw = glm::radians(camera.render_from ? camera.render_from->yaw : camera.yaw);
                const float pitch = glm::radians(camera.render_from ? camera.render_from->pitch : camera.pitch);
                const glm::vec3 at = camera.view_position();
                world_sounds->update(session && scene ? &session->world() : nullptr,
                                     {{at.x, at.y, at.z},
                                      {std::sin(yaw), -std::cos(yaw), 0.0f},
                                      {std::cos(pitch) * std::cos(yaw), std::cos(pitch) * std::sin(yaw), std::sin(pitch)}},
                                     menu_open || creating || paused, menu_open || creating || paused ? 0.0f : dt);
            }
            sound_lap("sounds");
            if (!talk) {
                voiced_talk = nullptr;
                voiced = 0;
            }
            if (talk && (talk != voiced_talk || talk->said() != voiced)) {
                // A new NPC line: its voice, the best one the game has.
                voiced_talk = talk;
                voiced = talk->said();
                line_events.reset();
                line_cut = false;
                mixer.stop(voice);
                voice = 0;
                voice_trails = false;
                // The best voice file the game has, made ready now.
                PendingVoice next;
                next.npc = talk->npc();
                next.at = static_cast<float>(scene_clock) + kVoiceDelay;
                for (const std::string& path : talk->voice_files()) {
                    if (const auto data = gfs->read(path)) {
                        try {
                            next.clip = std::async(std::launch::async,
                                                   [bytes = *data, path, sounds = world_sounds.get()]()
                                                       -> std::shared_ptr<const formats::AudioClip> {
                                                       formats::AudioClip clip = formats::decode_mp3(bytes);
                                                       if (sounds) {
                                                           clip = sounds->evened(std::move(clip), path);
                                                       }
                                                       return std::make_shared<const formats::AudioClip>(std::move(clip));
                                                   })
                                            .share();
                        } catch (const std::exception& e) {
                            std::cout << path << ": " << e.what() << std::endl;
                        }
                        next.path = path;
                        next.line = voice_line(*gfs, path);
                        break;
                    }
                }
                next.speaker = game::line_speaker_entity(session->world(), next.line.actor, next.npc);
                if (next.speaker != next.npc) {
                    std::cout << "line said by " << next.line.actor << std::endl;
                }
                for (const sim::EntityId id : {next.npc, next.speaker}) {
                    if (faces.find(id) == faces.end()) {
                        if (const sim::Entity* npc = session->world().entity(id)) {
                            faces.emplace(npc->id(), load_face(*gfs, *npc));
                        }
                    }
                }
                pending_voice = std::move(next);
                // A line with nothing to answer but (Auto-End) closes the
                // conversation as it is given: the view is the player's
                // again at once, and the line is said after (footage of the
                // original: Doris's and the Chang brothers' last lines). The
                // box shows it, and the reply that led to it, as it fades.
                if (talk->auto_ends()) {
                    if (dialogue_box) {
                        const sim::Player* speaker = session->world().player();
                        const sim::Character* pc = speaker ? speaker->character() : nullptr;
                        dialogue_box->update(*talk, pc && pc->current("Clan") == *sim::clan_number("Malkavian"), true,
                                             static_cast<float>(scene_clock) - picked_at);
                    }
                    talk->continue_();
                    talk = session->dialogue();
                }
            } else if (!talk && voice && !voice_trails) {
                mixer.stop(voice);
                voice = 0;
            }
            if (pending_voice && static_cast<float>(scene_clock) >= pending_voice->at && session &&
                (!pending_voice->clip.valid() ||
                 pending_voice->clip.wait_for(std::chrono::seconds(0)) == std::future_status::ready)) {
                // Its time has come, whether or not the conversation still runs.
                PendingVoice due = std::move(*pending_voice);
                pending_voice.reset();
                if (!due.path.empty()) {
                    std::shared_ptr<const formats::AudioClip> clip;
                    try {
                        clip = due.clip.valid() ? due.clip.get() : nullptr;
                    } catch (const std::exception& e) {
                        std::cout << due.path << ": " << e.what() << std::endl;
                    }
                    if (clip) {
                        audio::Mixer::Voice said;
                        said.echo = settings.room_reverb ? 0.5f : 0.0f; // As near as a talk is (OpenBL's).
                        voice = mixer.play(std::move(clip), said);
                        mixer.set_ducker(voice); // The other sounds lowered under it (OpenBL's).
                    }
                    std::cout << "voice " << due.path << (voice ? "" : " (not played)") << std::endl;
                    voice_trails = !talk || talk->npc() != due.npc;
                    voice_npc = due.npc;
                    voice_face = due.speaker;
                    if (!voice_trails && due.speaker == due.npc) {
                        line_events = due.line.events;
                    } else if (!voice_trails && due.line.events) {
                        // Another says it: the NPC talked to keeps still
                        // (its body plays none of the speaker's events);
                        // the scene's scripts run all the same.
                        auto scripts = std::make_shared<std::vector<formats::VcdEvent>>();
                        for (const formats::VcdEvent& ev : *due.line.events) {
                            if (ev.type == "python") {
                                scripts->push_back(ev);
                            }
                        }
                        line_events = std::move(scripts);
                    }
                    if (const auto it = faces.find(due.speaker); it != faces.end()) {
                        it->second.speak(std::chrono::duration<float>(now - start_time).count(), std::move(due.line.lip),
                                         std::move(due.line.loud), std::move(due.line.expressions));
                    }
                }
            }
            const bool speaking = talk && mixer.playing(voice);
            // The line just given, its voice half a second off still: it is
            // being said as far as the conversation goes (no replies yet).
            const bool line_pending = talk && pending_voice && pending_voice->npc == talk->npc();
            if (scene) {
                Conversation conversation;
                if (talk) {
                    conversation.npc = talk->npc();
                    conversation.line = voiced;
                    conversation.speaking = speaking;
                    conversation.voice_time = speaking ? static_cast<float>(mixer.position(voice)) : 0.0f;
                    conversation.cut = line_cut;
                    conversation.events = line_events;
                    // DialogPOV: the NPC looks where the camera is heading.
                    if (shot_camera && shot_talk && !shot_camera->returning() && shot_camera->shot().dialog_pov) {
                        conversation.look_at = shot_camera->goal();
                    }
                }
                scene->converse(conversation);
            }
            // An NPC voicing a line outside a conversation (PlayDialogFile):
            // its mouth moves with the line's phonemes (the .lip beside it),
            // as the client's flex setup moves any speaker's; there is no
            // scene, so none of its expression or loud events.
            if (session && scene) {
                // A choreographed scene's actors: its expressions and loud
                // stretches on the scene's clock; over, their own again.
                const float steady = std::chrono::duration<float>(now - start_time).count();
                for (game::ChoreoScenes::SceneFace& f : scene->take_scene_faces()) {
                    if (faces.find(f.actor) == faces.end()) {
                        if (const sim::Entity* npc = session->world().entity(f.actor)) {
                            faces.emplace(f.actor, load_face(*gfs, *npc));
                        }
                    }
                    if (const auto it = faces.find(f.actor); it != faces.end()) {
                        it->second.scene(steady - f.ago, std::move(f.loud), std::move(f.expressions));
                    }
                }
                for (const sim::EntityId id : scene->take_ended_scene_faces()) {
                    if (const auto it = faces.find(id); it != faces.end()) {
                        it->second.end_scene();
                    }
                }
            }
            if (session && scene && world_sounds) {
                const sim::World& w = session->world();
                for (const auto& [id, sound] : w.voices()) {
                    if (w.voice(id) != sound || world_voiced[id] == sound) {
                        continue;
                    }
                    world_voiced[id] = sound;
                    if (faces.find(id) == faces.end()) {
                        if (const sim::Entity* npc = w.entity(id)) {
                            faces.emplace(id, load_face(*gfs, *npc));
                        }
                    }
                    if (const auto it = faces.find(id); it != faces.end()) {
                        formats::LipFile lip = voice_line(*gfs, "sound/" + w.sounds().at(sound).path).lip;
                        if (scene->scene_face(id)) {
                            it->second.scene_lip(std::move(lip)); // A scene's line: its clock stays the scene's.
                        } else {
                            it->second.speak(std::chrono::duration<float>(now - start_time).count(), std::move(lip), {}, {});
                        }
                    }
                }
            }
            // Faces: each NPC keeps its disposition's expression, or its AI
            // state's (docs/ANIMATION.md#faces); the one speaking pulls loud
            // expressions and moves its mouth in step with how far the voice
            // has played.
            for (auto& [id, face] : faces) {
                const auto disposition =
                    std::tuple{session->disposition_of(id), scene->face_state(id), scene->face_expression(id)};
                if (face_dispositions[id] != disposition) {
                    face_dispositions[id] = disposition;
                    face.set_disposition(power_face(
                        game::state_face(game::disposition_face(session->dispositions(), std::get<0>(disposition).first,
                                                                std::get<0>(disposition).second),
                                         std::get<1>(disposition)),
                        std::get<2>(disposition)));
                }
                // The one whose voice plays moves its mouth: in the
                // conversation, or saying its last line after it.
                const bool says = voice_face == id && (speaking || (voice_trails && mixer.playing(voice)));
                std::optional<float> voice_time = says ? std::optional(mixer.position(voice)) : std::nullopt;
                if (!voice_time && world_sounds) {
                    if (const sim::SoundId said = session->world().voice(id); said && world_voiced[id] == said) {
                        voice_time = world_sounds->position(said);
                    }
                }
                scene->set_face(id, face.controllers(std::chrono::duration<float>(now - start_time).count(), voice_time));
            }
            // Every other NPC with a face (docs/ANIMATION.md#faces): its
            // disposition's resting expression from the level's start
            // (CAI_BaseNPCTroika::Activate, 0x1028e310, sets its
            // default_disposition), or its AI state's. With nothing else
            // pulling, the face is still, so it is set only as either
            // changes; looked at every 0.03 s, the original's update step
            // within 512 units of the player. *OpenBL's:* farther NPCs are
            // looked at as often (the original's step grows with distance).
            resting_clock += dt;
            if (session && scene && resting_clock >= 0.03f) { // No game at the start menu.
                resting_clock = 0.0f;
                sim::World& w = session->world();
                const std::vector<sim::EntityId>& npcs = w.ids_of<sim::Npc>();
                for (std::size_t i = 0; i < npcs.size(); ++i) {
                    const sim::EntityId id = npcs[i];
                    const sim::Entity* e = w.entity(id);
                    if (!e || e->removed() || faces.contains(id) || !game::animated_face_class(e->classname())) {
                        continue;
                    }
                    const auto want =
                        std::tuple{session->disposition_of(id), scene->face_state(id), scene->face_expression(id)};
                    if (const auto was = resting_faces.find(id); was != resting_faces.end() && was->second == want) {
                        continue;
                    }
                    resting_faces[id] = want;
                    game::Face face = load_face(*gfs, *e);
                    face.set_disposition(power_face(
                        game::state_face(game::disposition_face(session->dispositions(), std::get<0>(want).first,
                                                                std::get<0>(want).second),
                                         std::get<1>(want)),
                        std::get<2>(want)));
                    scene->set_face(id, face.controllers(std::chrono::duration<float>(now - start_time).count(),
                                                         std::nullopt));
                }
            }
            if (talk && voice && !speaking) {
                // The line has been said, or cut short (NPCNotifyDoneTalking,
                // vampire.dll 0x100e4780): its action runs now; then a line
                // that ends or leads on by itself does.
                voice = 0;
                talk->npc_done_talking();
                talk = session->dialogue();
                if (talk && talk->waits()) {
                    talk->continue_();
                    talk = session->dialogue();
                }
            }
            // A stealth kill's camera shot wanted now (the player keeps moving
            // under it, unlike a conversation's); or a lock's being picked:
            // special-case.txt's Intrusion, which the lock's camera_cinematic
            // plays on it (vampire.dll 0x10225070; docs/scripting/locks.md).
            const sim::EntityId picking = session && scene ? session->world().lockpicking() : sim::kNoEntity;
            std::string stealth_shot = session && scene ? scene->stealth_shot() : std::string();
            if (stealth_shot.empty() && picking != sim::kNoEntity) {
                stealth_shot = "Intrusion";
            }
            if (scene) {
                scene->settle_zoom(camera);
            }
            if (menu_open || creating) {
                // The game waits.
            } else if (talk && (speaking || (line_pending && !talk->waits()))) {
                // A number key cuts the line short (the original's
                // dlg_interrupt); one not yet begun is not said at all. (A
                // line that only waits to be continued is another matter:
                // pressed on before its voice begins, it is said after the
                // conversation.)
                for (const platform::Key k : {platform::Key::Num1, platform::Key::Num2, platform::Key::Num3,
                                              platform::Key::Num4, platform::Key::Num5, platform::Key::Num6,
                                              platform::Key::Num7, platform::Key::Num8, platform::Key::Num9}) {
                    if (input.pressed(k)) {
                        mixer.stop(voice);
                        if (line_pending) {
                            // Not begun: cut all the same, and done
                            // (Interrupt, 0x102c0bb0, then FinishTalking).
                            pending_voice.reset();
                            talk->npc_done_talking();
                        }
                        line_cut = true;
                        if (const auto f = faces.find(line_pending ? talk->npc() : voice_face); f != faces.end()) {
                            f->second.cut();
                        }
                        break;
                    }
                }
                // The history (docs/UI.md#dialogue-history): the left button
                // and dlghist (HOME) show and hide it (ToggleHistory,
                // client.dll 0x10054b60); dlgscrlup and dlgscrldn (PGUP,
                // PGDN) and the wheel scroll it a line a step (0x10055260).
                if ((input.pressed(platform::MouseButton::Left) || command_pressed(input, "dlghist")) &&
                    !options.dialogue_npc_lines) {
                    dialogue_box->show_npc_line = !dialogue_box->show_npc_line;
                }
                dialogue_box->scroll((command_pressed(input, "dlgscrlup") ? 1 : 0) -
                                     (command_pressed(input, "dlgscrldn") ? 1 : 0) +
                                     static_cast<int>(std::lround(input.wheel())));
            } else if (talk && inventory_open) {
                // Bartering over the conversation: it waits.
            } else if (talk) {
                const platform::Key numbers[] = {platform::Key::Num1, platform::Key::Num2, platform::Key::Num3,
                                                 platform::Key::Num4, platform::Key::Num5, platform::Key::Num6,
                                                 platform::Key::Num7, platform::Key::Num8, platform::Key::Num9};
                for (std::size_t n = 0; n < std::size(numbers); ++n) {
                    if (input.pressed(numbers[n])) {
                        if (talk->waits() && n == 0) {
                            talk->continue_();
                        } else {
                            talk->choose(n);
                            // The reply picked shows alone from this frame
                            // on, whatever comes of it (the conversation
                            // may be over with it).
                            picked_at = static_cast<float>(scene_clock);
                            if (dialogue_box) {
                                const sim::Player* chooser = session->world().player();
                                const sim::Character* pc = chooser ? chooser->character() : nullptr;
                                dialogue_box->update(*talk, pc && pc->current("Clan") == *sim::clan_number("Malkavian"),
                                                     true, 0.0f);
                            }
                        }
                        break;
                    }
                }
                // The history (docs/UI.md#dialogue-history): the left button
                // and dlghist (HOME) show and hide it (ToggleHistory,
                // client.dll 0x10054b60); dlgscrlup and dlgscrldn (PGUP,
                // PGDN) and the wheel scroll it a line a step (0x10055260).
                if ((input.pressed(platform::MouseButton::Left) || command_pressed(input, "dlghist")) &&
                    !options.dialogue_npc_lines) {
                    dialogue_box->show_npc_line = !dialogue_box->show_npc_line;
                }
                dialogue_box->scroll((command_pressed(input, "dlgscrlup") ? 1 : 0) -
                                     (command_pressed(input, "dlgscrldn") ? 1 : 0) +
                                     static_cast<int>(std::lround(input.wheel())));
            } else if (sheet_open || inventory_open || (travel_map && travel_map->is_open()) || terminal ||
                       (hotkeys_window && hotkeys_window->is_open()) ||
                       (sign_window && sign_window->visible(wall_clock))) {
                // A screen is up: the player stands still. (A sign: the
                // original holds the player, 0x10212810; OpenBL's, until its
                // window has faded out, so the click that closed it does not
                // also attack.)
            } else if (shot_camera && shot_cine && !shot_camera->returning() && scene->walking()) {
                // A map's shot has the view (camera_cinematic,
                // docs/formats/camera_shots.md#the-maps-cameras): the player
                // is held (World::start_shot) and still falls and touches
                // triggers, facing as before it; the keys do nothing.
                // *OpenBL's:* the original holds only the walk, the jump and
                // the attacks, and its use still reaches from the eyes, unseen.
                static const platform::Input nothing;
                viewer::Camera eyes = camera;
                eyes.pitch = player_view.pitch;
                eyes.yaw = player_view.yaw;
                eyes.render_from.reset();
                const Profile::Scope profile("walk");
                scene->walk(nothing, eyes, std::min(dt, 0.1f));
            } else if (shot_camera && stealth_shot.empty()) {
                // Flying back to the player's eyes.
            } else if (scene->walking() && session && session->world().player_controller() != sim::kNoEntity) {
                // A controller NPC has the player (CreateControllerNPC): the
                // keys, the buttons and the mouse do nothing (0x10351090).
                static const platform::Input nothing;
                const Profile::Scope profile("walk");
                scene->walk(nothing, camera, std::min(dt, 0.1f));
            } else if (scene->walking()) {
                // Mouse look: the option, or +mlook held (in_mlook; the
                // original's config types +mlook at the start, so the key
                // matters only with the option off). +strafe: Camera::strafe.
                camera.mouse_look = settings.mouse_look || command_down(input, "+mlook");
                camera.strafe = command_down(input, "+strafe");
                camera.look(input, interactive); // Screenshot runs keep their view.
                camera.yaw += options.turn * std::min(dt, 0.1f);
                const Profile::Scope profile("walk");
                scene->walk(input, camera, std::min(dt, 0.1f));
            } else {
                camera.update(input, std::min(dt, 0.1f));
            }
            // A conversation without a camera (a call, or a shot named
            // nowhere) is seen from the player's view, which goes on as the
            // player stands held: the keys and the mouse do nothing, and a
            // call's third person comes in behind the player.
            if (talk && talk_shotless && !shot_camera && scene && scene->walking() && !menu_open && !creating) {
                static const platform::Input nothing;
                const Profile::Scope profile("walk");
                scene->walk(nothing, camera, std::min(dt, 0.1f));
            }
            // What the scripts ran on the console (createplayer).
            if (scene) {
                for (const std::string& line : scene->take_console()) {
                    run_console(line);
                }
            }
            // Whoever still has a line to say once the conversation is over
            // (it may have ended just now, by the keys above).
            if (scene && session) {
                const bool over = !session->dialogue();
                scene->set_still_speaking(over && pending_voice                           ? pending_voice->npc
                                          : over && voice_trails && mixer.playing(voice) ? voice_npc
                                                                                         : sim::kNoEntity);
            }
            // The conversation's camera shot: the NPC's "default_camera", or
            // one a line asks for (pc.SetCamera), moving on from where the
            // camera is.
            const auto requested = session ? session->world().take_camera_request() : std::nullopt;
            const formats::CameraShot* wanted = nullptr;
            // A map's camera_cinematic (docs/formats/camera_shots.md#the-maps-cameras):
            // its StartShot sets its shot on the player's camera, a
            // conversation's too; its EndShot, or the conversation's end,
            // takes the camera away whatever shot it runs (a cut to the eyes).
            std::optional<sim::World::CinematicShot> cine_started;
            bool cine_ended = false;
            if (session) {
                const sim::World& w = session->world();
                if (&w != shot_world || w.shot_serial() != shot_serial_seen) {
                    shot_world = &w;
                    shot_serial_seen = w.shot_serial();
                    cine_started = w.cinematic_shot();
                    cine_ended = !cine_started;
                }
            }
            if (!talk) {
                talk_shot_for = sim::kNoEntity;
                talk_shotless = false;
            }
            bool talk_began = talk && talk->npc() != talk_shot_for;
            bool talk_unshot = false; // pc.RemoveCamera: the conversation's camera goes now.
            if (cine_started && !talk_began) {
                wanted = session->camera_shot(cine_started->shot, true); // (Found: Session::advance.)
            } else if (cine_ended && talk && shot_camera && shot_cine && !shot_camera->returning()) {
                // *OpenBL's:* a conversation whose camera an EndShot took
                // away gets its own shot back (the original goes on with the
                // view at the eyes; no map ends a shot during one). Without
                // a conversation the shot is left below.
                talk_began = true;
            }
            if (!wanted && talk &&
                (talk_began || (!shot_camera && !talk_shotless) ||
                 (requested && !(shot_camera && shot_camera->returning())))) {
                const sim::Entity* npc = session->world().entity(talk->npc());
                const std::string_view name = npc ? npc->value("default_camera") : std::string_view{};
                if (requested && !requested->empty()) {
                    // pc.SetCamera (0x1017d020): DialogDefault where the
                    // name is found nowhere.
                    wanted = session->camera_shot(*requested);
                } else if (requested) {
                    // pc.RemoveCamera, the player's input (0x10171f10):
                    // SetCamera(0), the camera gone, a cut to the player's
                    // view. (Only Gary's conversation sends it.)
                    talk_unshot = true;
                } else if (npc && game::payphone_class(npc->classname())) {
                    // A call has no camera (0x10178280 sets one only for a
                    // partner that is not a CPayphone): it is a grapple,
                    // seen in third person (docs/scripting/feeding.md#payphones).
                } else if (name.empty()) {
                    wanted = session->camera_shot("DialogDefault"); // *OpenBL's*, for an NPC without the key.
                } else {
                    // The NPC's default_camera: a shot named nowhere (Johnny's
                    // "Johnny", Zhao's, Gary's, Chunk3's) makes no camera
                    // (0x10070470 gives up), and SetCamera(null) leaves the
                    // conversation to the player's view (docs/formats/camera_shots.md).
                    wanted = session->camera_shot(name, true);
                    talk_unshot = !wanted;
                }
                talk_shotless = !wanted;
                talk_shot_for = talk->npc();
                cine_started.reset();
            } else if (!wanted && !talk && !stealth_shot.empty() && !shot_camera) {
                // A stealth kill's shot (docs/scripting/stealth_kills.md),
                // while its events ask for it; it flies back after. A lock's,
                // while it is picked; cut back from after.
                wanted = session->camera_shot(stealth_shot);
            }
            if (wanted) {
                if (const formats::CameraShot* shot = wanted) {
                    // The camera keeps the eyes and where they look, to go
                    // back to; the shot starts from the view drawn.
                    const game::CameraView eyes{{camera.position.x, camera.position.y, camera.position.z},
                                                camera.pitch, camera.yaw, track_fov.value_or(camera.fov)};
                    game::CameraView here = eyes;
                    if (camera.render_from) {
                        const glm::vec3 p = camera.render_from->position;
                        here.position = {p.x, p.y, p.z};
                        here.pitch = camera.render_from->pitch;
                        here.yaw = camera.render_from->yaw;
                    }
                    if (!shot_camera) {
                        player_view = eyes;
                    }
                    shot_npc = talk ? talk->npc() : picking;
                    // The shot's field of view is the game's: horizontal at 4:3.
                    const float fov = glm::degrees(2.0f * std::atan(std::tan(glm::radians(shot->fov) * 0.5f) * 0.75f));
                    const bool reached = shot_camera && shot_camera->reached();
                    shot_camera.emplace(*shot, here, fov);
                    shot_talk = talk != nullptr;
                    // A conversation's camera is gone at its end, and so is a
                    // lock's (0x10225140 takes the player's view back), and a
                    // map's at its EndShot.
                    shot_cine = cine_started.has_value();
                    shot_cut = talk != nullptr || picking != sim::kNoEntity || shot_cine;
                    shot_named = shot_cine ? cine_started->named : decltype(shot_named){sim::kNoEntity, sim::kNoEntity,
                                                                                        sim::kNoEntity, sim::kNoEntity};
                    shot_draws_player = shot_cine && cine_started->draw_player;
                    if (reached) {
                        shot_camera->keep_reached();
                    }
                }
            }
            if (scene) {
                scene->set_shot_view_model(true); // No shot: nothing holds it back.
            }
            if (shot_camera) {
                camera.render_from.reset(); // The shot is drawn from the camera.
                camera.punch_pitch = camera.punch_yaw = 0.0f; // Its own angles alone.
                // A map's shot holds until its EndShot (or a conversation's end).
                const bool cine_holds = shot_cine && session && session->world().cinematic_shot().has_value();
                // (A conversation's SetCamera(null) takes whatever camera
                // the player has, a map's too: talk_unshot.)
                if (((!talk && !cine_holds) || talk_unshot) && stealth_shot.empty() && !shot_camera->returning()) {
                    // Back to the view drawn before (the eyes, or behind the player).
                    game::CameraView back = player_view;
                    if (const sim::Player* player = session->world().player()) {
                        const auto eye = player->eye();
                        back.position = {eye[0], eye[1], eye[2]};
                    }
                    if (const auto drawn = scene->player_view()) {
                        back.position = drawn->position;
                        back.pitch = drawn->pitch;
                        back.yaw = drawn->yaw;
                    }
                    if (shot_cut && !shot_talk && !shot_cine) {
                        back.pitch = shot_camera->view().pitch; // Looking at the lock.
                        back.yaw = shot_camera->view().yaw;
                    }
                    // A conversation's camera is gone at its end: a cut
                    // (vampire.dll 0x10178400), and a map's at its EndShot
                    // (0x10070990); a stealth kill's flies back.
                    shot_camera->leave(back, shot_cut || talk_unshot);
                }
                // A map's shot's Named points follow the entities its camera
                // named; a conversation's and a lock's, the NPC or the lock.
                shot_camera->update(std::min(dt, 0.1f), [&](const formats::ShotPoint& p, game::ShotSlot slot) {
                    const sim::EntityId named = shot_cine ? shot_named[static_cast<std::size_t>(slot)] : shot_npc;
                    return scene->shot_point(p, shot_npc, named);
                });
                // (A copy: the camera is reset below.)
                const game::CameraView v = shot_camera->view();
                scene->set_shot_view_model(shot_camera->draws_view_model());
                camera.position = {v.position[0], v.position[1], v.position[2]};
                camera.pitch = v.pitch;
                camera.yaw = v.yaw;
                camera.fov = v.fov;
                if (shot_camera->returning() && shot_camera->reached()) {
                    shot_camera.reset();
                    // The eyes again, looking where they did; level after a
                    // conversation, as the original's view comes back (its
                    // footage, twice: the yaw kept, the pitch 0).
                    camera.pitch = shot_talk ? 0.0f : player_view.pitch;
                    camera.yaw = player_view.yaw; // (After a map's shot, as before it: OpenBL's.)
                    if (shot_cut && !shot_talk && !shot_cine) {
                        // From a lock: looking at it, as the original turns
                        // the player to it (0x10224440's last call).
                        camera.pitch = v.pitch;
                        camera.yaw = v.yaw;
                    }
                    if (const sim::Player* player = session->world().player()) {
                        const auto eye = player->eye();
                        camera.position = {eye[0], eye[1], eye[2]};
                    }
                    // Drawn from where the shot left off until walking places the view again.
                    if (const auto drawn = scene->player_view()) {
                        camera.render_from = viewer::Camera::Eye{
                            {drawn->position[0], drawn->position[1], drawn->position[2]}, drawn->pitch, drawn->yaw};
                    }
                }
            }
            const bool cine_view = shot_camera && shot_cine && !shot_camera->returning();
            if (scene) {
                scene->set_shot_body(cine_view ? std::optional<bool>(shot_draws_player) : std::nullopt);
            }
            // The view drawn: the camera's, but a shot's drawn between its
            // steps (ShotCamera::drawn_view) where nothing else has the
            // picture. The game goes by the camera itself.
            const auto drawn_camera = [&] {
                viewer::Camera c = camera;
                if (shot_camera && !camera.render_from) {
                    const game::CameraView d = shot_camera->drawn_view();
                    c.render_from = viewer::Camera::Eye{{d.position[0], d.position[1], d.position[2]}, d.pitch, d.yaw};
                    c.fov = d.fov;
                }
                return c;
            };
            // A cutscene's camera (camera_track; docs/scripting/camera_tracks.md):
            // the view from where the position track is, looking at where
            // the target track is, as client.dll blends it with the eyes'
            // (0x100ffb90). It has the view over a conversation's shot too:
            // the shot's camera flies unseen under it (the dialogue box comes
            // up when it arrives), and is cut to when the track ends
            // (footage of the original, sp_giovanni_5).
            const auto track = session && scene && !menu_open && !creating ? session->world().camera_override()
                                                                           : std::nullopt;
            if (track) {
                if (!track_fov) {
                    track_fov = shot_camera ? player_view.fov : camera.fov;
                }
                const float w = track->weight * track->weight * (3.0f - 2.0f * track->weight);
                const glm::vec3 eye = camera.position, ahead = camera.forward();
                const glm::vec3 at = track->position ? glm::vec3((*track->position)[0], (*track->position)[1],
                                                                 (*track->position)[2])
                                                     : eye;
                // No target track: it looks as the player looks (the
                // original leaves the last target there).
                const glm::vec3 to = track->target ? glm::vec3((*track->target)[0], (*track->target)[1],
                                                               (*track->target)[2])
                                                   : at + ahead * 240.0f;
                const glm::vec3 from = glm::mix(eye, at, w);
                const glm::vec3 d = glm::mix(eye + ahead * 240.0f, to, w) - from;
                viewer::Camera::Eye view{from, camera.pitch, camera.yaw};
                if (glm::dot(d, d) > 1e-6f) {
                    view.pitch = glm::degrees(std::atan2(d.z, std::hypot(d.x, d.y)));
                    if (std::hypot(d.x, d.y) > 1e-4f) {
                        view.yaw = glm::degrees(std::atan2(d.y, d.x));
                    }
                }
                view.roll = w * track->roll;
                camera.render_from = view;
                if (track->fov > 0) {
                    // The track's is the game's: horizontal at 4:3.
                    const float fov =
                        glm::degrees(2.0f * std::atan(std::tan(glm::radians(track->fov) * 0.5f) * 0.75f));
                    camera.fov = glm::mix(*track_fov, fov, w);
                }
            } else if (track_fov) {
                // The camera is the player's again, or a conversation's shot's
                // (which draws from the camera itself, with its own lens).
                if (!shot_camera) {
                    camera.fov = *track_fov;
                    if (!scene || !scene->walking()) {
                        camera.render_from.reset(); // Walking places the view itself.
                    }
                }
                track_fov.reset();
            }
            // The cinematic bars follow the track's weight (unsmoothed), a
            // whole of the way over cl_cinebar_time (0.5 s) and not past it
            // (client.dll's CViewRender::DrawCinematicBars, 0x101a03a0).
            {
                const float target = track ? std::clamp(track->weight, 0.0f, 1.0f) : 0.0f;
                const float step = dt / 0.5f;
                cinebars = cinebars <= target ? std::min(cinebars + step, target) : std::max(cinebars - step, target);
            }
            // A computer in use: the view goes up to its screen, square on,
            // over half a second, and back as the player leaves it (footage
            // of the original; the screen fills about half the view's height).
            {
                const bool at_screen = terminal && terminal_font && scene && session;
                if (at_screen && !terminal_rect) {
                    terminal_rect = scene->screen_rect(terminal_entity, camera.position);
                }
                if (terminal_rect) {
                    terminal_blend = std::clamp(terminal_blend + (at_screen ? dt : -dt) / kTerminalViewTime, 0.0f, 1.0f);
                    if (terminal_blend > 0.0f) {
                        const render::PropRenderer::ScreenRect& r = *terminal_rect;
                        const glm::vec3 centre(r.centre[0], r.centre[1], r.centre[2]);
                        const glm::vec3 normal(r.normal[0], r.normal[1], r.normal[2]);
                        const float distance =
                            r.height * 0.5f / (kTerminalViewFill * std::tan(glm::radians(camera.fov) * 0.5f));
                        const float w = terminal_blend * terminal_blend * (3.0f - 2.0f * terminal_blend);
                        const glm::vec3 eye = camera.position, ahead = camera.forward();
                        const glm::vec3 from = glm::mix(eye, centre + normal * distance, w);
                        const glm::vec3 d = glm::mix(eye + ahead * distance, centre, w) - from;
                        viewer::Camera::Eye view{from, camera.pitch, camera.yaw};
                        if (glm::dot(d, d) > 1e-6f) {
                            view.pitch = glm::degrees(std::atan2(d.z, std::hypot(d.x, d.y)));
                            if (std::hypot(d.x, d.y) > 1e-4f) {
                                view.yaw = glm::degrees(std::atan2(d.y, d.x));
                            }
                        }
                        camera.render_from = view;
                        terminal_view = true;
                    } else {
                        terminal_rect.reset();
                    }
                }
                if (terminal_view && terminal_blend <= 0.0f) {
                    terminal_view = false;
                    if (!scene || !scene->walking()) {
                        camera.render_from.reset(); // Walking places the view itself.
                    }
                }
            }
            // snapshot (F10): the frame as screenshots/<map>NNNN.tga, the first
            // number free from a count kept since the start ("Snapshot"
            // without a map; engine.dll 0x20027260). OpenBL's: in its user
            // folder (beside its quick saves), not the game's.
            if (command_pressed(input, "snapshot")) {
                snapshot_pending = true;
            }
            // Quick save and load (the original's F9 "save quick", F12 "load
            // quick"), as OpenBL's own saves in the user folder.
            if (session && !creating && !menu_open && !session->dialogue() &&
                (command_pressed(input, "save quick") || command_pressed(input, "load quick"))) {
                const std::filesystem::path quick = user_saves / "quick.oblsave";
                if (command_pressed(input, "save quick")) {
                    const auto it = ui_strings.tokens.find("GameUI_QuickSave");
                    write_save(quick, it != ui_strings.tokens.end() ? it->second : "Quick Save");
                } else if (std::filesystem::exists(quick)) {
                    load_game(quick);
                }
            }
            // An autosave the map asked for (trigger_autosave; the engine's
            // "autosave" writes autosave.sav), as OpenBL's own save beside
            // the quick save. Played runs only: test runs leave the folder be.
            if (session && session->world().take_autosave() && interactive) {
                write_save(user_saves / "autosave.oblsave", "Autosave");
            }
            if (input.pressed(platform::Key::F8)) {
                char args[128];
                std::snprintf(args, sizeof(args), "--pos %.2f %.2f %.2f --angles %.2f %.2f", camera.position.x,
                              camera.position.y, camera.position.z, camera.pitch, camera.yaw);
                window.set_clipboard_text(args);
                std::printf("%s\nshot %.2f %.2f %.2f %.2f %.2f\n", args, camera.position.x, camera.position.y,
                            camera.position.z, camera.pitch, camera.yaw);
                std::fflush(stdout);
            }
            ++title_frames;
            if (interactive && now - title_time >= std::chrono::milliseconds(250)) {
                const float fps = static_cast<float>(title_frames) / std::chrono::duration<float>(now - title_time).count();
                char status[160];
                std::snprintf(status, sizeof(status), " - pos %.0f %.0f %.0f  angles %.0f %.0f - %.0f fps - %s%s",
                              camera.position.x, camera.position.y, camera.position.z, camera.pitch, camera.yaw, fps,
                              scene->walking() ? "walking" : ("speed " + std::to_string(static_cast<int>(camera.speed))).c_str(),
                              paused ? " - paused" : "");
                window.set_title(title + status);
                title_time = now;
                title_frames = 0;
            }
            bool shot_capture = false;
            if (shot_index < shots.size()) {
                const Shot& s = shots[shot_index];
                camera.position = s.position;
                camera.pitch = s.pitch;
                camera.yaw = s.yaw;
                shot_capture = ++shot_frame >= kShotSettleFrames;
            }

            const bool in_sequence = options.screenshot && options.sequence > 0 && frame >= options.frames;
            const bool capture =
                (options.screenshot && (in_sequence || (options.sequence == 0 && !options.capture_at && frame == options.frames) ||
                                        (options.capture_at && run_time >= *options.capture_at))) ||
                shot_capture;
            const bool snapshot = snapshot_pending && !capture;
            const float time =
                in_sequence && options.time ? *options.time + static_cast<float>(frame - options.frames) / options.sequence_fps
                                            : options.time.value_or(scene_clock);
            // The map's frame (docs/ARCHITECTURE.md, decision 7): its
            // simulation runs on (Scene::advance) while the render thread
            // still draws the frame before; once that is drawn, the
            // renderers take this frame's state (update), and the render
            // thread draws it (record) with the HUD and submits it.
            const bool map_frame = !(menu_open && menu_scene) && !(creating && sheet) && scene && scene->records_apart();
            const viewer::Camera drawn_view = drawn_camera();
            if (map_frame && !window.minimized()) {
                const Profile::Scope profile("advance");
                scene->advance(time);
            }
            {
                const Profile::Scope profile("render thread wait");
                render_thread.join();
            }
            if (capture || snapshot) {
                device->request_capture();
            }
            rhi::CommandList* cmd = nullptr;
            {
                const Profile::Scope profile("begin_frame");
                // Black where nothing is drawn, as the original clears (the
                // RHI's default is a dark blue-grey): seen when the view goes
                // straight to the window (bloom and ambient occlusion off)
                // and looks at nothing, e.g. from inside solid with noclip.
                rhi::FrameDesc frame;
                frame.clear_color[0] = frame.clear_color[1] = frame.clear_color[2] = 0.0f;
                cmd = device->begin_frame(frame);
            }
            if (!cmd) {
                continue;
            }
            const float aspect = static_cast<float>(device->frame_width()) / static_cast<float>(device->frame_height());
            bool record_later = false; // The map's draws, on the render thread.
            bool ui_later = false;     // The HUD's.
            if (menu_open && menu_scene) {
                const auto [ww, wh] = window.size();
                const float mx = input.mouse_x() * static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                const float my = input.mouse_y() * static_cast<float>(device->frame_height()) / static_cast<float>(std::max(wh, 1));
                menu_scene->point(load_open || options_open ? std::nullopt : main_menu->hovered_label(), options.point ? options.point->x : mx,
                                  options.point ? options.point->y : my, static_cast<float>(device->frame_width()),
                                  static_cast<float>(device->frame_height()), std::min(dt, 0.1f));
                const float menu_time = in_sequence ? options.time.value_or(0.0f) + static_cast<float>(frame - options.frames) / options.sequence_fps
                                                    : options.time.value_or(menu_clock);
                menu_scene->draw(*cmd, aspect, menu_time);
                ui_renderer->begin(device->frame_width(), device->frame_height(), menu_time);
                main_menu->draw(!load_open && !options_open && !(confirm_dialog && confirm_dialog->is_open()));
                if (options_open) {
                    options_dialog->draw();
                }
                if (load_open) {
                    load_dialog->draw();
                }
                if (confirm_dialog) {
                    confirm_dialog->draw();
                }
                if (loading_screen && loading_screen->is_open()) {
                    loading_screen->draw(); // New Game's, over the menu.
                }
                if (console_dialog && console_dialog->is_open()) {
                    console_dialog->draw(wall_clock); // Over the menu (docs/UI.md#console).
                }
                ui_renderer->draw(*cmd);
            } else if (creating && sheet) {
                // Black, then the sheet once there is a character, then the
                // wizard's pop-up over it. The character stands on the sheet
                // as on the character screen (both tabs: the Base tab's
                // street, faint behind the Sheet tab's windows), in the
                // clothes it starts in.
                std::optional<PanelRequest> panel;
                if (creation && session && !wizard) {
                    const render::UiRect r = sheet->model_rect();
                    panel = PanelRequest{game::player_body_model(session->rules(), creation->character(), 0),
                                         "ACT_CHARSHEET_FIDGET"};
                    panel->offset = std::array<float, 3>{32.0f, -20.0f, -190.0f};
                    panel->tilt = 8.0f;
                    panel->width = static_cast<std::uint32_t>(std::max(1.0f, r.w));
                    panel->height = static_cast<std::uint32_t>(std::max(1.0f, r.h));
                    panel->x = r.x;
                    panel->y = r.y;
                    panel->screen_width = static_cast<int>(device->frame_width());
                    panel->screen_height = static_cast<int>(device->frame_height());
                    // Dragged across with the left button it turns, 1440
                    // degrees over the screen's width (0x1018bdc0), as on the
                    // character screen; a new body starts unturned.
                    if (panel->model != panel_model) {
                        panel_model = panel->model;
                        panel_yaw = 0.0f;
                    }
                    const auto [ww, wh] = window.size();
                    const float sx = static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                    const float px = input.mouse_x() * sx, py = input.mouse_y() * sx;
                    if (input.pressed(platform::MouseButton::Left)) {
                        panel_dragging = px >= r.x && px <= r.x + r.w && py >= r.y && py <= r.y + r.h;
                    } else if (!input.down(platform::MouseButton::Left)) {
                        panel_dragging = false;
                    }
                    if (panel_dragging && r.w > 0) {
                        panel_yaw = std::remainder(panel_yaw + input.mouse_dx() * sx * 1440.0f / static_cast<float>(device->frame_width()), 360.0f);
                    }
                    panel->yaw = panel_yaw;
                } else {
                    panel_dragging = false;
                }
                // Not the game's map (it waits behind creation): black, and
                // the panel's character.
                Scene& shown = creation_scene ? *creation_scene : *scene;
                shown.set_panel(panel);
                // On the menus' clock: no game runs to move the scene's.
                shown.draw(*cmd, camera.projection(aspect), camera.view(), camera, static_cast<float>(menu_clock));
                ui_renderer->begin(device->frame_width(), device->frame_height(), menu_clock);
                if (creation) {
                    sheet->model_picture = shown.panel_texture();
                    sheet->draw(creation->character());
                    sheet->model_picture = nullptr;
                }
                if (wizard) {
                    wizard_screen->draw(*wizard);
                }
                if (console_dialog && console_dialog->is_open()) {
                    console_dialog->draw(wall_clock);
                }
                ui_renderer->draw(*cmd);
            } else {
                // The model panel this frame (docs/UI.md#model-panels): the
                // inventory's infomodel, ACT_IDLE (0x10184c42); the character
                // screen's body, ACT_CHARSHEET_FIDGET, 190 units off and
                // tilted 8 degrees (0x10174026). Dragging across it with the
                // left button turns it 1440 degrees over the screen's width
                // (0x1018bdc0).
                std::optional<PanelRequest> panel;
                const sim::Character* panel_pc =
                    session && session->world().player() ? session->world().player()->character() : nullptr;
                std::optional<render::UiRect> panel_rect;
                if (panel_pc && !menu_open && inventory && inventory_open) {
                    panel_rect = inventory->picture_rect();
                    panel = PanelRequest{inventory->info_model(*panel_pc), "ACT_IDLE"};
                } else if (panel_pc && !menu_open && sheet && sheet_open) {
                    panel_rect = sheet->model_rect();
                    panel = PanelRequest{scene->body_model(), "ACT_CHARSHEET_FIDGET"};
                    panel->offset = std::array<float, 3>{32.0f, -20.0f, -190.0f};
                    panel->tilt = 8.0f;
                }
                if (panel && panel_rect) {
                    if (panel->model != panel_model) {
                        panel_model = panel->model;
                        panel_yaw = 0.0f; // A new model: a new panel entity, unturned.
                    }
                    const auto [ww, wh] = window.size();
                    const float sx = static_cast<float>(device->frame_width()) / static_cast<float>(std::max(ww, 1));
                    const float px = input.mouse_x() * sx, py = input.mouse_y() * sx;
                    const render::UiRect& r = *panel_rect;
                    if (input.pressed(platform::MouseButton::Left)) {
                        panel_dragging = px >= r.x && px <= r.x + r.w && py >= r.y && py <= r.y + r.h;
                    } else if (!input.down(platform::MouseButton::Left)) {
                        panel_dragging = false;
                    }
                    if (panel_dragging && r.w > 0) {
                        panel_yaw = std::remainder(panel_yaw + input.mouse_dx() * sx * 1440.0f / static_cast<float>(device->frame_width()), 360.0f);
                    }
                    panel->yaw = panel_yaw;
                    panel->width = static_cast<std::uint32_t>(std::max(1.0f, r.w));
                    panel->height = static_cast<std::uint32_t>(std::max(1.0f, r.h));
                    panel->x = r.x;
                    panel->y = r.y;
                    panel->screen_width = static_cast<int>(device->frame_width());
                    panel->screen_height = static_cast<int>(device->frame_height());
                } else {
                    panel_model.clear();
                    panel_dragging = false;
                }
                scene->set_panel(panel);
                {
                    // Bloom, ambient occlusion, light shafts and enhanced
                    // water (OpenBL's): capture runs draw without them, as
                    // their shots were made, unless given --bloom, --ao,
                    // --shafts or --enhanced-water.
                    game::Settings drawn = settings;
                    drawn.bloom = options.bloom ? *options.bloom
                                                : !(options.screenshot || options.shots) && settings.bloom;
                    drawn.ambient_occlusion = options.occlusion ? *options.occlusion
                                                                : !(options.screenshot || options.shots) &&
                                                                      settings.ambient_occlusion;
                    drawn.light_shafts = options.shafts ? *options.shafts
                                                        : !(options.screenshot || options.shots) && settings.light_shafts;
                    drawn.enhanced_water = options.enhanced_water ? *options.enhanced_water
                                                                  : !(options.screenshot || options.shots) &&
                                                                        settings.enhanced_water;
                    drawn.enhanced_rain = options.enhanced_rain ? *options.enhanced_rain
                                                                : !(options.screenshot || options.shots) &&
                                                                      settings.enhanced_rain;
                    drawn.tone_mapping = options.tone_mapping ? *options.tone_mapping
                                                              : !(options.screenshot || options.shots) &&
                                                                    settings.tone_mapping;
                    drawn.wet_reflections = options.wet_reflections ? *options.wet_reflections
                                                                    : !(options.screenshot || options.shots) &&
                                                                          settings.wet_reflections;
                    drawn.puddles = options.puddles ? *options.puddles
                                                    : !(options.screenshot || options.shots) && settings.puddles;
                    drawn.lamp_shadows = options.lamp_shadows ? *options.lamp_shadows
                                                              : !(options.screenshot || options.shots) &&
                                                                    settings.lamp_shadows;
                    drawn.skin_shading = options.skin ? *options.skin
                                                      : !(options.screenshot || options.shots) && settings.skin_shading;
                    drawn.floor_reflections = options.floor_reflections ? *options.floor_reflections
                                                                        : !(options.screenshot || options.shots) &&
                                                                              settings.floor_reflections;
                    drawn.lasting_blood = options.lasting_blood ? *options.lasting_blood
                                                                : !(options.screenshot || options.shots) &&
                                                                      settings.lasting_blood;
                    drawn.dust_in_light = options.dust ? *options.dust
                                                       : !(options.screenshot || options.shots) && settings.dust_in_light;
                    drawn.wet_characters = options.wet_characters ? *options.wet_characters
                                                                  : !(options.screenshot || options.shots) &&
                                                                        settings.wet_characters;
                    drawn.smooth_lighting = options.smooth_lighting ? *options.smooth_lighting
                                                                    : !(options.screenshot || options.shots) &&
                                                                          settings.smooth_lighting;
                    drawn.soft_particles = options.soft_particles ? *options.soft_particles
                                                                  : !(options.screenshot || options.shots) &&
                                                                        settings.soft_particles;
                    drawn.wet_footsteps = options.wet_footsteps ? *options.wet_footsteps
                                                                : !(options.screenshot || options.shots) &&
                                                                      settings.wet_footsteps;
                    drawn.realistic_glass = options.realistic_glass ? *options.realistic_glass
                                                                    : !(options.screenshot || options.shots) &&
                                                                          settings.realistic_glass;
                    drawn.wind = options.wind ? *options.wind : !(options.screenshot || options.shots) && settings.wind;
                    scene->set_options(drawn);
                }
                if (map_frame) {
                    const Profile::Scope profile("update");
                    scene->update(drawn_view.projection(aspect), drawn_view.view(), drawn_view, time);
                    // A model panel's picture is drawn before the HUD shows it.
                    if (scene->record_first()) {
                        const Profile::Scope record("record");
                        scene->record(*cmd);
                    } else {
                        record_later = true;
                    }
                } else {
                    const Profile::Scope profile("draw");
                    scene->draw(*cmd, drawn_view.projection(aspect), drawn_view.view(), drawn_view, time);
                }
            }
            // Under a map's shot the HUD shows only with the shot's ShowHud
            // (only special-case.txt's Intrusion and Hacking set it).
            // In a conversation the dialogue box stays.
            const bool shot_hides_hud = cine_view && !shot_talk && !shot_camera->shot().show_hud;
            if (!menu_open && !creating && session && hud && options.hud && !shot_hides_hud) {
                // What use would reach from the camera, for the use cursor.
                hud_clock = time;
                sim::World& world = session->world();
                const glm::vec3 f = camera.forward();
                const sim::EntityId target =
                    world.player() && world.lockpicking() == sim::kNoEntity
                                   ? world.use_target(world.player()->id(), {camera.position.x, camera.position.y,
                                                                             camera.position.z},
                                                      {f.x, f.y, f.z})
                                   : sim::kNoEntity;
                ui_renderer->begin(device->frame_width(), device->frame_height(), time);
                // The cinematic bars (docs/scripting/camera_tracks.md#the-cinematic-bars):
                // black above and below, cutting the picture to 16:9 at most,
                // each solid for (1 - cl_cinebar_fuzz) x half x a^3 and fading
                // out to half x a^(1/3) (cl_cinebar_power 3). None on a
                // window 16:9 or wider.
                {
                    const float fw = static_cast<float>(device->frame_width());
                    const float fh = static_cast<float>(device->frame_height());
                    const float half = (fh - fw * 0.5625f) * 0.5f;
                    if (cinebars > 0.0f && half > 0.0f) {
                        const float solid = 0.9f * half * std::pow(cinebars, 3.0f);
                        const float outer = half * std::pow(cinebars, 1.0f / 3.0f);
                        ui_renderer->fill({0.0f, 0.0f, fw, solid}, render::UiColor{0, 0, 0, 1});
                        ui_renderer->fill({0.0f, fh - solid, fw, solid}, render::UiColor{0, 0, 0, 1});
                        // The fade, a strip a pixel (OpenBL's: the original's
                        // is a quad shaded from opaque to clear).
                        const int strips = std::clamp(static_cast<int>(std::ceil(outer - solid)), 0, 256);
                        const float each = strips > 0 ? (outer - solid) / static_cast<float>(strips) : 0.0f;
                        for (int i = 0; i < strips; ++i) {
                            const float a = 1.0f - (static_cast<float>(i) + 0.5f) / static_cast<float>(strips);
                            const float y = solid + each * static_cast<float>(i);
                            ui_renderer->fill({0.0f, y, fw, each}, render::UiColor{0, 0, 0, a});
                            ui_renderer->fill({0.0f, fh - y - each, fw, each}, render::UiColor{0, 0, 0, a});
                        }
                    }
                }
                // Damage floaters (docs/UI.md#damage-floaters): each number a
                // digit a sprite over its victim, facing the view, its digits
                // set along the view's left. Not while talking, nor with the
                // option off, nor while the cinematic bars show at all (on
                // any window, drawn or not: client.dll's 0x1009a870 asks
                // CViewRender, 0x10192850).
                if (settings.damage_floaters && !session->dialogue() && scene && cinebars <= 0.0f) {
                    const viewer::Camera drawn = drawn_camera();
                    const glm::mat4 projection = drawn.projection(aspect);
                    const glm::mat4 view_projection = projection * drawn.view();
                    const float yaw = glm::radians(drawn.render_from ? drawn.render_from->yaw : drawn.yaw);
                    const glm::vec3 left(-std::sin(yaw), std::cos(yaw), 0.0f);
                    const float fw = static_cast<float>(device->frame_width()), fh = static_cast<float>(device->frame_height());
                    for (const game::DamageFloaters::Drawn& num : scene->floaters()) {
                        // Ones, tens, hundreds: one digit in the middle, two
                        // at 0.4 of the spacing either side, three a spacing apart.
                        const int digits[3] = {num.amount % 10, num.amount / 10 % 10, num.amount / 100 % 10};
                        const int count = num.amount >= 100 ? 3 : num.amount >= 10 ? 2 : 1;
                        for (int i = 0; i < count; ++i) {
                            const float place = count == 1 ? 0.0f : count == 2 ? (i == 0 ? -0.4f : 0.4f) : static_cast<float>(i - 1);
                            const glm::vec3 at = glm::vec3(num.position[0], num.position[1], num.position[2]) + left * (place * num.spacing);
                            const glm::vec4 clip = view_projection * glm::vec4(at, 1.0f);
                            if (clip.w <= 2.0f) {
                                continue;
                            }
                            const float x = (clip.x / clip.w * 0.5f + 0.5f) * fw, y = (clip.y / clip.w * 0.5f + 0.5f) * fh;
                            const float h = 32.0f * num.scale * std::abs(projection[1][1]) / clip.w * fh * 0.5f;
                            const float w = h * 0.5f;
                            ui_renderer->image("sprites/floaters/number" + std::to_string(digits[i]),
                                               {x - w * 0.5f, y - h * 0.5f, w, h},
                                               render::UiColor{num.colour[0], num.colour[1], num.colour[2], num.alpha});
                        }
                    }
                }
                // The screen's fades (env_fade; a script leaving the map,
                // ChangeMap, fades it to black first; the player hurt), under
                // the HUD. A modulating fade is engine/modulatesinglecolor,
                // which Bloodlines makes additive (CRender::ViewDrawFade).
                if (const sim::World::FadeView fade = world.screen_fade_view(); fade.alpha > 0.0f) {
                    const render::UiRect all{0.0f, 0.0f, static_cast<float>(device->frame_width()),
                                             static_cast<float>(device->frame_height())};
                    const render::UiColor colour{fade.color[0], fade.color[1], fade.color[2], fade.alpha};
                    if (fade.modulate) {
                        ui_renderer->fill_additive(all, colour);
                    } else {
                        ui_renderer->fill(all, colour);
                    }
                }
                // Footage of the original: in a conversation the HUD fades
                // out over 2 s, and back in after; the box fades in over
                // 0.8 s once it has something to show (with the camera at
                // the NPC), and out the same way after the talk.
                game::Dialogue* conversation = session->dialogue();
                if (conversation) {
                    const sim::Character* pc = world.player() ? world.player()->character() : nullptr;
                    // A line whose voice is about to begin counts as being
                    // said: its replies wait, as they do while it is heard.
                    dialogue_box->update(*conversation, pc && pc->current("Clan") == *sim::clan_number("Malkavian"),
                                         mixer.playing(voice) || conversation->said() != voiced ||
                                             (pending_voice && pending_voice->npc == conversation->npc()),
                                         static_cast<float>(scene_clock) - picked_at);
                    dialogue_box->fade(dt); // The replies' own alpha (docs/UI.md#replies-fading-in).
                }
                const bool box_up = conversation && dialogue_box->has_content() &&
                                    (!shot_camera || shot_camera->reached());
                const float ui_dt = std::min(dt, 0.1f);
                // A camera track has the view: the HUD is gone at once and
                // whole, its notices waiting, and is back when the track
                // ends; only then does a conversation fade it (footage of
                // the original, sp_giovanni_5).
                const bool track_on = world.camera_override().has_value();
                if (track_on) {
                    hud_opacity = 1.0f;
                } else {
                    hud_opacity = std::clamp(hud_opacity + (conversation ? -ui_dt : ui_dt) / 2.0f, 0.0f, 1.0f);
                }
                // From footage: the box comes up over 0.8 s the first time in
                // a conversation and over a quarter of a second after
                // that (the replies as a line ends or is cut), and goes in
                // about a third of a second. The reply just picked keeps
                // it up for its half second, the conversation over or not.
                const bool reply_held = static_cast<float>(scene_clock) - picked_at < ui::DialogueBox::kReplyHold;
                if (box_up || reply_held) {
                    box_opacity = std::min(box_opacity + ui_dt / (box_seen ? 0.25f : 0.8f), 1.0f);
                    box_seen = box_seen || box_opacity >= 1.0f;
                } else {
                    box_opacity = std::max(box_opacity - ui_dt / ui::DialogueBox::kReplyFade, 0.0f);
                    box_seen = box_seen && (conversation || box_opacity > 0.0f);
                }
                // Leaving the quest log on a region sees its quests: their
                // green turns white (quest_log_close, vampire.dll 0x1017ce70).
                const bool quests_showing =
                    sheet_open && sheet_region_picked && sheet->tab == ui::CharacterSheet::Tab::QuestLog;
                if (quest_log_shown && (!quests_showing || *quest_log_shown != sheet->region)) {
                    if (sim::Character* c = world.player() ? world.player()->character() : nullptr) {
                        c->see_quests(*quest_log_shown);
                    }
                    quest_log_shown.reset();
                }
                if (quests_showing) {
                    quest_log_shown = sheet->region;
                }
                const sim::Character* pc = world.player() ? world.player()->character() : nullptr;
                sheet_region_picked = sheet_region_picked && sheet_open;
                if (sheet_open && pc) {
                    // The quest log opens on the region being played (OpenBL's:
                    // the original's keeps the region last picked, Santa Monica
                    // at first, on client.dll's player +0x15ec); its region
                    // names switch it.
                    if (!sheet_region_picked) {
                        const std::string& m = session->map();
                        sheet->region = m.starts_with("la_")   ? "downtown"
                                        : m.starts_with("hw_") ? "hollywood"
                                        : m.starts_with("ch_") ? "chinatown"
                                                               : "santamonica";
                        sheet_region_picked = true;
                    }
                    sheet->model_picture = scene->panel_texture();
                    sheet->draw(*pc);
                    sheet->model_picture = nullptr;
                    sheet_drawn = true;
                } else if (inventory_open && pc) {
                    inventory->set_picture(scene->panel_texture());
                    inventory->draw(*pc);
                    inventory->set_picture(nullptr);
                } else if (track_on) {
                    // Nothing of the HUD but its message lines; the centred
                    // notices wait their turn until it is back.
                    for (const sim::World::InfobarMessage& m : scene->take_infobars()) {
                        hud->infobar(m, time);
                    }
                    hud->draw_lines(&world, time);
                } else if (hud_opacity <= 0.0f) {
                    // Faded away by a conversation: the notices still show.
                    for (const sim::World::InfobarMessage& m : scene->take_infobars()) {
                        hud->infobar(m, time);
                    }
                    hud->draw_notices(time);
                } else {
                    ui_renderer->set_opacity(hud_opacity);
                    const auto [menu_items, menu_pick, menu_icon, menu_active] = scene->item_menu();
                    hud->set_item_menu(menu_items, menu_pick, menu_icon, menu_active);
                    hud->set_magazines(scene->magazines());
                    const auto [gun, gun_rounds, gun_size] = scene->readied_gun();
                    const sim::Player* holder = world.player();
                    const auto carried = holder && holder->character() ? holder->character()->ammo.find(gun)
                                                                       : decltype(holder->character()->ammo.end()){};
                    hud->set_readied_gun(gun, gun_rounds, gun_size,
                                         holder && holder->character() && carried != holder->character()->ammo.end()
                                             ? carried->second
                                             : 0);
                    // The sneak HUD (docs/UI.md#sneaking). On being spotted
                    // the original asks for player/stealth_discovered.wav,
                    // a file the shipped game lacks (a mod's would play).
                    const sim::SneakReading sneak = world.perception().sneak_reading(world);
                    if (sneak.spotted && !sneak_spotted && holder) {
                        world.play_sound(holder->id(), "player/stealth_discovered.wav");
                    }
                    sneak_spotted = sneak.spotted;
                    hud->set_sneak(sneak);
                    for (const sim::World::InfobarMessage& m : scene->take_infobars()) {
                        hud->infobar(m, time);
                    }
                    hud->set_stealth_target(scene->stealth_target());
                    hud->set_wielded(scene->wielded());
                    {
                        // The holstered ring lit with the use target straight
                        // under the view (client.dll 0x1005e720: a trace of
                        // 160 units from the view, every content, that hits
                        // the target itself). Only something that can be used:
                        // the target info's target is what the use finders
                        // find, where World::use_target answers with whatever
                        // its line meets first (an enemy, a crate).
                        ui::Hud::Crosshair ch = scene->crosshair();
                        if (target != sim::kNoEntity && world.player() && world.use_icon(target)) {
                            const glm::vec3 to = camera.position + f * 160.0f;
                            const sim::Trace aim = world.trace(
                                {camera.position.x, camera.position.y, camera.position.z}, {to.x, to.y, to.z}, {0, 0, 0},
                                {0, 0, 0},
                                sim::contents::Use | sim::contents::PlayerClip | sim::contents::MonsterClip,
                                world.player()->id());
                            ch.aimed = aim.entity >= 0 && static_cast<sim::EntityId>(aim.entity) == target;
                        }
                        hud->set_crosshair(std::move(ch));
                    }
                    hud->set_allow_renewables(settings.auto_renew_disciplines);
                    scene->set_allow_renewables(settings.auto_renew_disciplines);
                    {
                        std::vector<ui::Hud::BossBar> bars;
                        for (const game::BossBars::Bar& b : scene->bosses()) {
                            bars.push_back({b.name, b.percent});
                        }
                        hud->set_bosses(std::move(bars), time);
                    }
                    hud->set_frenzy_count(scene->frenzy_count(), time);
                    hud->set_feed(scene->feed_reading(), time);
                    hud->set_grab(scene->grab_left());
                    // At a computer the view is its screen's: nothing to aim at or use.
                    const bool at_computer = terminal && terminal_font.has_value();
                    hud->draw(&world, conversation || at_computer ? sim::kNoEntity : target, time, !at_computer);
                    ui_renderer->set_opacity(1.0f);
                    hud->draw_notices(time);
                }
                if (sign_window) {
                    sign_window->draw(wall_clock);
                }
                if (death_sign) {
                    death_sign->draw(wall_clock);
                }
                if (travel_map) {
                    travel_map->draw();
                }
                if (info_window) {
                    for (sim::World::InfoWindowMessage& m : world.take_info_windows()) {
                        info_window->message(m.open, std::move(m.text));
                    }
                    info_window->draw(time);
                }
                if (hotkeys_window) {
                    hotkeys_window->draw();
                }
                if (terminal && terminal_screen) {
                    std::string hint;
                    if (terminal->asks_password()) {
                        if (const sim::Rules* rules = session->world().rules()) {
                            if (const auto it = rules->name_tables.find("Hacking_Strings");
                                it != rules->name_tables.end() && !it->second.empty()) {
                                hint = it->second[0];
                            }
                        }
                    }
                    // On its monitor (or a keypad's screen), the terminal
                    // needs only the hint; without the game's font it is
                    // drawn over the view.
                    terminal_screen->draw(*terminal, hint, time, terminal_font.has_value());
                }
                if (loading_screen) {
                    loading_screen->draw();
                }
                dialogue_box->draw(box_opacity);
                ui_later = true;
            }
            // The console over the game (and over no HUD, as under a shot).
            if (console_dialog && console_dialog->is_open() && !(menu_open && menu_scene) && !(creating && sheet)) {
                if (!ui_later) {
                    ui_renderer->begin(device->frame_width(), device->frame_height(), menu_clock);
                    ui_later = true;
                }
                console_dialog->draw(wall_clock);
            }
            {
                // The rest of the frame, on the render thread.
                Scene* const recorded = record_later ? scene.get() : nullptr;
                render::UiRenderer* const ui = ui_later ? ui_renderer.get() : nullptr;
                rhi::Device* const d = device.get();
                render_thread.run([recorded, ui, d, cmd] {
                    if (recorded) {
                        const Profile::Scope profile("record");
                        recorded->record(*cmd);
                    }
                    if (ui) {
                        const Profile::Scope profile("ui draw");
                        ui->draw(*cmd);
                    }
                    const Profile::Scope profile("end_frame");
                    d->end_frame();
                });
            }
            if (capture || snapshot) {
                render_thread.join(); // The frame captured.
            }

            if (snapshot) {
                snapshot_pending = false;
                if (const auto image = device->take_capture()) {
                    const std::filesystem::path dir = user_dir / "screenshots";
                    std::error_code ec;
                    std::filesystem::create_directories(dir, ec);
                    const std::string base = session ? session->map() : std::string("Snapshot");
                    std::filesystem::path out;
                    do {
                        char name[64];
                        std::snprintf(name, sizeof(name), "%04d.tga", snapshot_count++);
                        out = dir / (base + name);
                    } while (std::filesystem::exists(out) && snapshot_count < 10000);
                    try {
                        formats::write_tga(out, image->rgba, image->width, image->height);
                        std::cout << "snapshot: " << out.string() << "\n";
                    } catch (const std::exception& e) {
                        std::cout << "snapshot: " << e.what() << "\n";
                    }
                }
            }
            if (capture) {
                const auto image = device->take_capture();
                if (!image) {
                    throw std::runtime_error("capture failed");
                }
                std::filesystem::path out =
                    shot_capture ? options.shots_dir / (shots[shot_index].name + ".png") : *options.screenshot;
                if (in_sequence) {
                    char index[16];
                    std::snprintf(index, sizeof(index), "_%03d", frame - options.frames);
                    out.replace_filename(out.stem().string() + index + out.extension().string());
                }
                formats::write_png(out, image->rgba, image->width, image->height);
                std::cout << "wrote " << out.string() << " (" << image->width << "x" << image->height << ") at pos "
                          << camera.position.x << " " << camera.position.y << " " << camera.position.z << " angles "
                          << camera.pitch << " " << camera.yaw << "\n";
                // How fast it ran (for comparing builds): the frames drawn over the time run.
                std::cout << "frames: " << frame << " in " << run_time << " s\n";
                for (const auto& [name, seconds] : Profile::snapshot()) {
                    std::cout << "  " << name << ": " << 1000.0 * seconds / std::max(frame, 1) << " ms a frame\n";
                }
                if (scene) {
                    if (const std::string feet = scene->footsteps_report(); !feet.empty()) {
                        std::cout << feet << "\n";
                    }
                }
                if (world_sounds && session) {
                    if (const game::StormSounds::State& storm = world_sounds->storm(); storm.rain > 0.0f || storm.thunders) {
                        std::cout << "storm sounds: rain " << storm.rain << ", in the open " << storm.heard.open << ", sides";
                        for (const game::RainVoice& v : storm.heard.sides) {
                            std::cout << " " << v.gain << "/" << v.muffle;
                        }
                        std::cout << ", roof " << storm.heard.roof.gain << "/" << storm.heard.roof.muffle << ", "
                                  << storm.thunders << " thunders\n";
                    }
                    std::cout << "sounds: " << world_sounds->playing() << " playing of "
                              << session->world().sounds().size() << " the map has\n";
                }
                if (!shot_capture && (!in_sequence || frame + 1 >= options.frames + options.sequence)) {
                    if (options.save_to && session) {
                        write_save(*options.save_to, session->map());
                    }
                    break;
                }
                if (!shot_capture) {
                    ++frame;
                    continue;
                }
                shot_frame = 0;
                if (++shot_index == shots.size()) {
                    break;
                }
            }
            ++frame;
        }
        render_thread.join();
        render_thread.report();
        device->wait_idle();
    } // GPU resources are released before the device.
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(parse_args(argc, argv));
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
}
