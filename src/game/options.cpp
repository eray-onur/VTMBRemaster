#include "openbl/game/options.hpp"

#include "openbl/game/wall_cover.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <map>
#include <sstream>

namespace openbl::game {

namespace {

std::string lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// The quoted (or bare) words of a line: "+forward"  "Move forward".
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::size_t i = 0;
    while (i < line.size()) {
        if (std::isspace(static_cast<unsigned char>(line[i]))) {
            ++i;
        } else if (line[i] == '"') {
            const auto end = line.find('"', i + 1);
            out.push_back(line.substr(i + 1, end == std::string::npos ? std::string::npos : end - i - 1));
            i = end == std::string::npos ? line.size() : end + 1;
        } else if (line.compare(i, 2, "//") == 0) {
            break;
        } else {
            std::size_t end = i;
            while (end < line.size() && !std::isspace(static_cast<unsigned char>(line[end]))) {
                ++end;
            }
            out.push_back(line.substr(i, end - i));
            i = end;
        }
    }
    return out;
}

std::vector<std::vector<std::string>> lines_of(std::string_view text) {
    std::vector<std::vector<std::string>> out;
    std::istringstream in{std::string(text)};
    std::string line;
    while (std::getline(in, line)) {
        if (auto w = words(line); !w.empty()) {
            out.push_back(std::move(w));
        }
    }
    return out;
}

bool same(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

std::string number(float v) {
    std::ostringstream o;
    o << v;
    return o.str();
}

std::vector<std::vector<std::string>> lines_of(const vfs::GameFileSystem& files, const std::string& path) {
    std::vector<std::vector<std::string>> out;
    const auto data = files.read(path);
    if (!data) {
        return out;
    }
    std::istringstream in(std::string(reinterpret_cast<const char*>(data->data()), data->size()));
    std::string line;
    while (std::getline(in, line)) {
        if (auto w = words(line); !w.empty()) {
            out.push_back(std::move(w));
        }
    }
    return out;
}

// The game's own command that casts the discipline in hand.
constexpr std::string_view kCast = "vdiscipline_last";

} // namespace

Bindings Bindings::defaults(const vfs::GameFileSystem& files) {
    Bindings b;
    if (const auto data = files.read("cfg/default.cfg")) {
        b.run(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), nullptr);
    }
    b.use_cast(mod_cast(files));
    b.add_own(true, true, &files);
    return b;
}

std::string Bindings::mod_cast(const vfs::GameFileSystem& files) {
    const auto actions = lines_of(files, "scripts/kb_act.lst");
    const auto listed = [&](std::string_view command) {
        return std::any_of(actions.begin(), actions.end(),
                           [&](const auto& w) { return w.size() >= 2 && same(w[0], command); });
    };
    if (listed(kCast)) {
        return {};
    }
    // config.cfg first: it ran after default.cfg in the original.
    for (const char* file : {"cfg/config.cfg", "cfg/default.cfg"}) {
        if (const auto data = files.read(file)) {
            Bindings b;
            b.run(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), nullptr);
            if (const std::string cast = b.command("MOUSE2"); !cast.empty() && listed(cast)) {
                return cast;
            }
        }
    }
    return {};
}

void Bindings::use_cast(std::string_view cast) {
    if (cast.empty()) {
        return;
    }
    for (auto& [key, command] : binds_) {
        if (same(command, kCast)) {
            command = cast;
        }
    }
}

void Bindings::add_own(bool shoulder, bool cover, const vfs::GameFileSystem* files) {
    if (shoulder && command("x").empty() && keys("swapshoulder").empty()) {
        bind("x", "swapshoulder");
    }
    if (!kWallCover || !cover || !keys("takecover").empty()) {
        return;
    }
    Bindings started;
    for (const char* file : {"cfg/autoexec.cfg", "cfg/user.cfg"}) {
        if (const auto data = files ? files->read(file) : std::nullopt) {
            started.run(std::string_view(reinterpret_cast<const char*>(data->data()), data->size()), nullptr);
        }
    }
    for (const char* key : {"y", "q"}) {
        if (command(key).empty() && started.command(key).empty()) {
            bind(key, "takecover");
            return;
        }
    }
}

void Bindings::move_cover(const vfs::GameFileSystem& files) {
    const std::vector<std::string> now = keys("takecover");
    if (now.size() == 1 && same(now.front(), "q")) {
        unbind("q");
    } else if (!now.empty() || command("q").empty()) {
        return; // A key of the player's choice, or cleared by them.
    }
    add_own(false, true, &files);
}

int Bindings::add_mod_keys(const vfs::GameFileSystem& files) {
    const auto text_of = [](const std::optional<std::vector<std::byte>>& data) {
        return data ? std::string_view(reinterpret_cast<const char*>(data->data()), data->size()) : std::string_view();
    };
    const auto game_binds = files.read_game("cfg/default.cfg"), mod_binds = files.read("cfg/default.cfg");
    const auto game_page = files.read_game("scripts/kb_act.lst");
    if (!game_binds || !mod_binds || files.mods().empty()) {
        return 0;
    }
    Bindings game, mod;
    game.run(text_of(game_binds), nullptr);
    mod.run(text_of(mod_binds), nullptr);
    const auto actions = lines_of(text_of(game_page));
    const auto listed = [&](std::string_view command) {
        return std::any_of(actions.begin(), actions.end(),
                           [&](const auto& w) { return w.size() >= 2 && same(w[0], command); });
    };
    int added = 0;
    for (const auto& [key, command] : mod.binds_) {
        if (command.empty() || !game.keys(command).empty() || listed(command) || !keys(command).empty()) {
            continue;
        }
        const std::string now = this->command(key);
        if (now.empty() || (same(now, game.command(key)) && !listed(now))) {
            bind(key, command);
            ++added;
        }
    }
    return added;
}

void Bindings::run(std::string_view text, Settings* settings) {
    for (const auto& w : lines_of(text)) {
        if (w[0] == "unbindall") {
            unbind_all();
        } else if (w[0] == "bind" && w.size() >= 3) {
            bind(w[1], w[2]);
        } else if (w[0] == "unbind" && w.size() >= 2) {
            unbind(w[1]);
        } else if (settings && w.size() >= 2) {
            const float v = static_cast<float>(std::atof(w[1].c_str()));
            const bool on = v != 0.0f;
            Settings& s = *settings;
            if (w[0] == "name") {
                s.player_name = w[1];
            } else if (w[0] == "sensitivity") {
                s.sensitivity = std::clamp(v, 1.0f, 20.0f);
            } else if (w[0] == "m_pitch") {
                s.reverse_mouse = v < 0.0f;
            } else if (w[0] == "m_filter") {
                s.mouse_filter = on;
            } else if (w[0] == "in_mlook") {
                s.mouse_look = on;
            } else if (w[0] == "volume") {
                s.volume = std::clamp(v, 0.0f, 1.0f);
            } else if (w[0] == "cl_captions") {
                s.subtitles = on;
            } else if (w[0] == "dsp_on") {
                s.environmental_effects = on;
            } else if (w[0] == "hisound") {
                s.high_quality_audio = on;
            } else if (w[0] == "cl_v_bump_mapping") {
                s.bump_mapping = on;
            } else if (w[0] == "cl_v_shadows") {
                s.shadows = std::clamp(static_cast<int>(v), 0, 3);
            } else if (w[0] == "cl_v_geometric_detail") {
                s.geometric_detail = std::clamp(v, 0.0f, 5.0f);
            } else if (w[0] == "cl_v_combat_effects") {
                s.combat_effects = on;
            } else if (w[0] == "cl_v_gamma") {
                s.gamma = std::clamp(v, 1.0f, 3.0f);
            } else if (w[0] == "particle_scale") {
                s.particles = std::clamp(v, 0.2f, 1.0f);
            } else if (w[0] == "screen_width") {
                s.screen_width = static_cast<std::uint32_t>(std::max(v, 0.0f));
            } else if (w[0] == "screen_height") {
                s.screen_height = static_cast<std::uint32_t>(std::max(v, 0.0f));
            } else if (w[0] == "screen_windowed") {
                s.windowed = on;
            } else if (w[0] == "default_fov") {
                s.fov = std::clamp(v, kMinFov, kMaxFov);
            } else if (w[0] == "mat_antialias") {
                // The sample count: the highest choice it reaches.
                s.antialias = v >= 8.0f ? 3 : v >= 4.0f ? 2 : v >= 2.0f ? 1 : 0;
            } else if (w[0] == "fps_max") {
                s.fps_max = v > 0.0f ? std::clamp(v, 0.1f, 1000.0f) : 0.0f; // engine.dll's bounds.
            } else if (w[0] == "mat_vsync") {
                s.vsync = on;
            } else if (w[0] == "mat_sharp_reflections") {
                s.sharp_reflections = on;
            } else if (w[0] == "mat_floor_reflections") {
                s.floor_reflections = on;
            } else if (w[0] == "mat_lasting_blood") {
                s.lasting_blood = on;
            } else if (w[0] == "mat_dust_in_light") {
                s.dust_in_light = on;
            } else if (w[0] == "mat_bloom") {
                s.bloom = on;
            } else if (w[0] == "mat_ambient_occlusion") {
                s.ambient_occlusion = on;
            } else if (w[0] == "mat_light_shafts") {
                s.light_shafts = on;
            } else if (w[0] == "mat_enhanced_water") {
                s.enhanced_water = on;
            } else if (w[0] == "mat_enhanced_rain") {
                s.enhanced_rain = on;
            } else if (w[0] == "mat_tone_mapping") {
                s.tone_mapping = on;
            } else if (w[0] == "mat_smooth_gradients") {
                s.smooth_gradients = on;
            } else if (w[0] == "mat_wet_reflections") {
                s.wet_reflections = on;
            } else if (w[0] == "mat_puddles") {
                s.puddles = on;
            } else if (w[0] == "mat_lamp_shadows") {
                s.lamp_shadows = on;
            } else if (w[0] == "mat_model_lighting") {
                s.model_lighting = on;
            } else if (w[0] == "mat_skin_shading") {
                s.skin_shading = on;
            } else if (w[0] == "mat_conversation_face") {
                s.conversation_face = on;
            } else if (w[0] == "mat_wet_characters") {
                s.wet_characters = on;
            } else if (w[0] == "mat_surface_detail") {
                s.surface_detail = on;
            } else if (w[0] == "mat_smooth_lightmaps") {
                s.smooth_lighting = on;
            } else if (w[0] == "mat_soft_particles") {
                s.soft_particles = on;
            } else if (w[0] == "mat_wind") {
                s.wind = on;
            } else if (w[0] == "snd_duck_dialogue") {
                s.dialogue_ducking = on;
            } else if (w[0] == "snd_3d") {
                s.sound_3d = on;
            } else if (w[0] == "snd_room_reverb") {
                s.room_reverb = on;
            } else if (w[0] == "snd_distance_effects") {
                s.distance_effects = on;
            } else if (w[0] == "snd_even_voices") {
                s.even_voices = on;
            } else if (w[0] == "snd_headphones") {
                s.headphones = on;
            } else if (w[0] == "snd_storm_sounds") {
                s.storm_sounds = on;
            } else if (w[0] == "snd_balanced_mix") {
                s.balanced_mix = on;
            } else if (w[0] == "snd_restored_sounds") {
                s.restored_sounds = on;
            } else if (w[0] == "snd_music_on_beat") {
                s.music_on_beat = on;
            } else if (w[0] == "snd_small_sounds") {
                s.small_sounds = on;
            } else if (w[0] == "snd_hunted_music") {
                s.hunted_music = on;
            } else if (w[0] == "snd_hungry_hearts") {
                s.hungry_hearts = on;
            } else if (w[0] == "mat_wet_footsteps") {
                s.wet_footsteps = on;
            } else if (w[0] == "mat_realistic_glass") {
                s.realistic_glass = on;
            } else if (w[0] == "mat_sky_flashes") {
                s.sky_flashes = on;
            } else if (w[0] == "mat_original_look") {
                s.original_look = on;
            } else if (w[0] == "vdiscipline_allow_renewables") {
                s.auto_renew_disciplines = on;
            } else if (w[0] == "damage_floaters") {
                s.damage_floaters = on;
            } else if (w[0] == "cl_tp_crosshair_aim") {
                s.third_person_crosshair_aim = on;
            } else if (w[0] == "cl_tp_shoulder") {
                s.shoulder_view = on;
            } else if (w[0] == "cl_tp_shoulder_left") {
                s.shoulder_left = on;
            } else if (w[0] == "cl_tp_cover") {
                s.wall_cover = on;
            } else if (w[0] == "cl_tp_ring") {
                s.third_person_ring = on;
            } else if (w[0] == "sv_alternative_balancing") {
                s.alternative_balancing = on;
            }
        }
    }
}

std::string Bindings::command(std::string_view key) const {
    for (const auto& [k, c] : binds_) {
        if (same(k, key)) {
            return c;
        }
    }
    return {};
}

std::vector<std::string> Bindings::keys(std::string_view command) const {
    std::vector<std::string> out;
    for (const auto& [k, c] : binds_) {
        if (same(c, command)) {
            out.push_back(k);
        }
    }
    return out;
}

void Bindings::bind(std::string_view key, std::string_view command) {
    for (auto& [k, c] : binds_) {
        if (same(k, key)) {
            c = std::string(command);
            return;
        }
    }
    binds_.emplace_back(std::string(key), std::string(command));
}

void Bindings::unbind(std::string_view key) {
    std::erase_if(binds_, [&](const auto& b) { return same(b.first, key); });
}

std::string config_text(const Bindings& bindings, const Settings& s) {
    std::string out = "// OpenBL's config.cfg: the key bindings and the options (docs/UI.md#options).\n";
    out += std::string(kModKeysMark) + "\n" + std::string(kCoverKeyMark) + "\nunbindall\n";
    for (const auto& [k, c] : bindings.all()) {
        out += "bind \"" + k + "\" \"" + c + "\"\n";
    }
    const auto cvar = [&](const char* name, const std::string& v) { out += std::string(name) + " \"" + v + "\"\n"; };
    {
        std::string name = s.player_name; // (A quote would end the line's value.)
        std::replace(name.begin(), name.end(), '"', '\'');
        cvar("name", name);
    }
    cvar("sensitivity", number(s.sensitivity));
    cvar("m_pitch", s.reverse_mouse ? "-0.022" : "0.022");
    cvar("m_filter", s.mouse_filter ? "1" : "0");
    cvar("in_mlook", s.mouse_look ? "1" : "0");
    cvar("volume", number(s.volume));
    cvar("cl_captions", s.subtitles ? "1" : "0");
    cvar("dsp_on", s.environmental_effects ? "1" : "0");
    cvar("hisound", s.high_quality_audio ? "1" : "0");
    cvar("cl_v_bump_mapping", s.bump_mapping ? "1" : "0");
    cvar("cl_v_shadows", std::to_string(s.shadows));
    cvar("cl_v_geometric_detail", number(s.geometric_detail));
    cvar("cl_v_combat_effects", s.combat_effects ? "1" : "0");
    cvar("cl_v_gamma", number(s.gamma));
    cvar("particle_scale", number(s.particles));
    cvar("vdiscipline_allow_renewables", s.auto_renew_disciplines ? "1" : "0");
    cvar("damage_floaters", s.damage_floaters ? "1" : "0");
    cvar("cl_tp_crosshair_aim", s.third_person_crosshair_aim ? "1" : "0"); // OpenBL's.
    cvar("cl_tp_shoulder", s.shoulder_view ? "1" : "0");                   // OpenBL's.
    cvar("cl_tp_shoulder_left", s.shoulder_left ? "1" : "0");              // OpenBL's.
    cvar("cl_tp_ring", s.third_person_ring ? "1" : "0"); // OpenBL's.
    cvar("sv_alternative_balancing", s.alternative_balancing ? "1" : "0"); // OpenBL's.
    if (kWallCover) {
        cvar("cl_tp_cover", s.wall_cover ? "1" : "0"); // OpenBL's.
    }
    // OpenBL's: the screen, the field of view, anti-aliasing, the frame rate
    // limit (the original's own cvar, which it does not save), vertical sync,
    // sharp reflections, bloom, ambient occlusion, dialogue ducking and 3D
    // sound.
    cvar("screen_width", std::to_string(s.screen_width));
    cvar("screen_height", std::to_string(s.screen_height));
    cvar("screen_windowed", s.windowed ? "1" : "0");
    cvar("default_fov", number(s.fov));
    cvar("mat_antialias", std::to_string(msaa_samples(s)));
    cvar("fps_max", number(s.fps_max));
    cvar("mat_vsync", s.vsync ? "1" : "0");
    cvar("mat_sharp_reflections", s.sharp_reflections ? "1" : "0");
    cvar("mat_floor_reflections", s.floor_reflections ? "1" : "0");
    cvar("mat_lasting_blood", s.lasting_blood ? "1" : "0");
    cvar("mat_dust_in_light", s.dust_in_light ? "1" : "0");
    cvar("mat_bloom", s.bloom ? "1" : "0");
    cvar("mat_ambient_occlusion", s.ambient_occlusion ? "1" : "0");
    cvar("mat_light_shafts", s.light_shafts ? "1" : "0");
    cvar("mat_enhanced_water", s.enhanced_water ? "1" : "0");
    cvar("mat_enhanced_rain", s.enhanced_rain ? "1" : "0");
    cvar("mat_tone_mapping", s.tone_mapping ? "1" : "0");
    cvar("mat_smooth_gradients", s.smooth_gradients ? "1" : "0");
    cvar("mat_wet_reflections", s.wet_reflections ? "1" : "0");
    cvar("mat_puddles", s.puddles ? "1" : "0");
    cvar("mat_lamp_shadows", s.lamp_shadows ? "1" : "0");
    cvar("mat_model_lighting", s.model_lighting ? "1" : "0");
    cvar("mat_skin_shading", s.skin_shading ? "1" : "0");
    cvar("mat_conversation_face", s.conversation_face ? "1" : "0");
    cvar("mat_wet_characters", s.wet_characters ? "1" : "0");
    cvar("mat_surface_detail", s.surface_detail ? "1" : "0");
    cvar("mat_smooth_lightmaps", s.smooth_lighting ? "1" : "0");
    cvar("mat_soft_particles", s.soft_particles ? "1" : "0");
    cvar("mat_wind", s.wind ? "1" : "0");
    cvar("snd_duck_dialogue", s.dialogue_ducking ? "1" : "0");
    cvar("snd_3d", s.sound_3d ? "1" : "0");
    cvar("snd_room_reverb", s.room_reverb ? "1" : "0");
    cvar("snd_distance_effects", s.distance_effects ? "1" : "0");
    cvar("snd_even_voices", s.even_voices ? "1" : "0");
    cvar("snd_headphones", s.headphones ? "1" : "0");
    cvar("snd_storm_sounds", s.storm_sounds ? "1" : "0");
    cvar("snd_balanced_mix", s.balanced_mix ? "1" : "0");
    cvar("snd_restored_sounds", s.restored_sounds ? "1" : "0");
    cvar("snd_music_on_beat", s.music_on_beat ? "1" : "0");
    cvar("snd_small_sounds", s.small_sounds ? "1" : "0");
    cvar("snd_hunted_music", s.hunted_music ? "1" : "0");
    cvar("snd_hungry_hearts", s.hungry_hearts ? "1" : "0");
    cvar("mat_wet_footsteps", s.wet_footsteps ? "1" : "0");
    cvar("mat_realistic_glass", s.realistic_glass ? "1" : "0");
    cvar("mat_sky_flashes", s.sky_flashes ? "1" : "0");
    cvar("mat_original_look", s.original_look ? "1" : "0");
    return out;
}

KeyTable KeyTable::load(const vfs::GameFileSystem& files) {
    KeyTable t;
    for (const auto& w : lines_of(files, "scripts/kb_act.lst")) {
        if (w.size() >= 2) {
            t.actions.emplace_back(w[0], w[1]);
        }
    }
    // OpenBL's own commands, after the one they go with.
    const auto camera = std::find_if(t.actions.begin(), t.actions.end(),
                                     [](const auto& a) { return same(a.first, "togglecamera"); });
    const auto swap = t.actions.insert(camera == t.actions.end() ? camera : camera + 1,
                                       {"swapshoulder", "Swap Shoulder (Guns)"});
    if (kWallCover) {
        t.actions.insert(swap + 1, {"takecover", "Take Cover (Guns)"});
    }
    for (const auto& w : lines_of(files, "scripts/kb_keys.lst")) {
        if (w.size() >= 2) {
            t.numbers.emplace_back(lower(w[1]), std::atoi(w[0].c_str()));
        }
    }
    return t;
}

std::vector<KeyBinding> key_bindings(const KeyTable& table, const Bindings& bindings) {
    // Key numbers (scripts/kb_keys.lst: number, name, ...): the menu lists an
    // action's keys from the highest number down (UPARROW before w, a
    // before the comma), as if each key it meets in order pushed the one
    // before it to Alternate.
    const auto number_of = [&](const std::string& key) {
        const std::string l = lower(key);
        for (const auto& [name, n] : table.numbers) {
            if (name == l) {
                return n;
            }
        }
        return 0;
    };
    std::vector<KeyBinding> out;
    for (const auto& [command, action] : table.actions) {
        KeyBinding b{command, action, {}, {}};
        std::vector<std::pair<int, std::string>> k;
        for (const std::string& key : bindings.keys(command)) {
            k.emplace_back(number_of(key), key);
        }
        std::stable_sort(k.begin(), k.end(), [](const auto& x, const auto& y) { return x.first > y.first; });
        if (!k.empty()) {
            b.key = k[0].second;
        }
        if (k.size() > 1) {
            b.alternate = k[1].second;
        }
        out.push_back(std::move(b));
    }
    return out;
}

std::vector<KeyBinding> key_bindings(const vfs::GameFileSystem& files) {
    return key_bindings(KeyTable::load(files), Bindings::defaults(files));
}

} // namespace openbl::game
