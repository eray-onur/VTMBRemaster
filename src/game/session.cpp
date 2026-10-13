#include "openbl/game/session.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/player.hpp"

#include <cmath>
#include <cstdio>
#include <stdexcept>

namespace openbl::game {

std::string map_name(std::string_view name) {
    std::string out = formats::normalize_game_path(name);
    if (out.starts_with("maps/")) {
        out.erase(0, 5);
    }
    if (out.ends_with(".bsp")) {
        out.resize(out.size() - 4);
    }
    return out;
}

Session::Session(const vfs::GameFileSystem& files, SessionOptions options)
    : files_(files), options_(std::move(options)), rules_(sim::Rules::load(files)) {
    // Checks the clan now rather than at the first map.
    (void)sim::Character::from_template(rules_, "Player_" + options_.clan, options_.female ? 0 : 1);
    scripts_ = std::make_unique<script::PythonHost>(script::read_from(files_), options_.output);
}

Session::~Session() {
    scripts_->bind(nullptr);
}

Session::Map* Session::find(std::string_view name) {
    for (const auto& m : maps_) {
        if (m->name == map_name(name)) {
            return m.get();
        }
    }
    return nullptr;
}

Session::Map& Session::load(std::string_view name) {
    const std::string path = "maps/" + map_name(name) + ".bsp";
    const auto data = files_.read(path);
    if (!data) {
        throw std::runtime_error("map not found: " + path);
    }
    auto map = std::make_unique<Map>();
    map->name = path.substr(5, path.size() - 9);
    map->bsp = std::make_unique<formats::BspFile>(formats::parse_bsp(*data));
    map->world = std::make_unique<sim::World>(*map->bsp, scripts_.get());
    map->world->set_rules(&rules_);
    if (options_.on_new_world) {
        options_.on_new_world(*map->world);
    }
    maps_.push_back(std::move(map));
    return *maps_.back();
}

void Session::enter(Map& map) {
    current_ = &map;
    scripts_->bind(map.world.get());
    if (const std::string_view level = map.world->entity(0)->value("levelscript"); !level.empty()) {
        scripts_->load_level(level);
    }
}

void Session::start(std::string_view name) {
    scripts_->bind(nullptr);
    current_ = nullptr;
    maps_.clear();
    Map& map = load(name);
    map.world->set_player_character(
        sim::Character::from_template(rules_, "Player_" + options_.clan, options_.female ? 0 : 1));
    enter(map);
    map.world->start(true);
    // The player exists before the map's start-up outputs run, as in the game.
    map.world->spawn_player();
}

bool Session::start_dialogue(sim::EntityId npc) {
    const sim::Entity* e = current_ ? current_->world->entity(npc) : nullptr;
    if (!e || !e->talks()) {
        return false;
    }
    const auto data = files_.read(formats::normalize_game_path(e->value("dialogname")));
    if (!data) {
        return false;
    }
    auto file = formats::parse_dlg({reinterpret_cast<const char*>(data->data()), data->size()});
    // Voice lines: sound/character/<the file's path without .dlg>/line<N>_col_<c>.mp3.
    std::string voices = "sound/character/" + formats::normalize_game_path(e->value("dialogname"));
    if (voices.ends_with(".dlg")) {
        voices.resize(voices.size() - 4);
    }
    // The NPC turns to face the player.
    if (const sim::Player* player = current_->world->player()) {
        const formats::Vec3 from = e->origin();
        const formats::Vec3 to = player->feet();
        if (to[0] != from[0] || to[1] != from[1]) {
            current_->world->entity(npc)->face(*current_->world,
                                               std::atan2(to[1] - from[1], to[0] - from[0]) * 57.29577951308232f);
        }
    }
    dialogue_ = std::make_unique<Dialogue>(std::move(file), *current_->world, *scripts_, npc, std::move(voices));
    return dialogue();
}

const formats::CameraShot* Session::camera_shot(std::string_view name) {
    if (!shots_loaded_) {
        shots_loaded_ = true;
        for (const std::string& path : files_.list_files()) {
            if (!path.starts_with("vdata/camerashots/") || !path.ends_with(".txt")) {
                continue;
            }
            const auto data = files_.read(path);
            if (!data) {
                continue;
            }
            auto shots = formats::parse_camera_shots({reinterpret_cast<const char*>(data->data()), data->size()});
            if (!shots.empty()) {
                shot_files_.emplace_back(path, shots_.size());
            }
            // Several files (dynamic2.txt, johnny.txt, ...) define a shot
            // named DialogDefault too.
            for (auto& shot : shots) {
                shots_.push_back(std::move(shot));
            }
        }
    }
    const std::string path = formats::normalize_game_path(name);
    for (const auto& [file, index] : shot_files_) {
        if (file == path) {
            return &shots_[index];
        }
    }
    for (const std::string_view n : {name, std::string_view("DialogDefault")}) {
        // The shot's own file first (dialogdefault.txt for DialogDefault),
        // then any other that defines it.
        const std::string file = "vdata/camerashots/" + formats::normalize_game_path(n) + ".txt";
        for (const auto& [f, index] : shot_files_) {
            if (f == file && formats::iequals(shots_[index].name, n)) {
                return &shots_[index];
            }
        }
        for (const formats::CameraShot& shot : shots_) {
            if (formats::iequals(shot.name, n)) {
                return &shot;
            }
        }
    }
    return nullptr;
}

const std::vector<formats::Disposition>& Session::dispositions() {
    if (!dispositions_) {
        dispositions_.emplace();
        if (const auto data = files_.read("vdata/system/dispositiontable.txt")) {
            formats::KvOptions options;
            options.escaped_quotes = true;
            *dispositions_ = formats::parse_dispositions(
                formats::parse_keyvalues({reinterpret_cast<const char*>(data->data()), data->size()}, options));
        }
    }
    return *dispositions_;
}

std::pair<std::string, int> Session::disposition_of(sim::EntityId npc) {
    const sim::Entity* e = current_ ? current_->world->entity(npc) : nullptr;
    if (!e) {
        return {"Neutral", 1};
    }
    if (const auto set = e->value("disposition"); !set.empty()) {
        return {std::string(set), static_cast<int>(e->number("disposition_level", 1.0f))};
    }
    const auto d = e->value("default_disposition");
    return {d.empty() ? std::string("Neutral") : std::string(d), 1};
}

Dialogue* Session::dialogue() {
    if (dialogue_ && !dialogue_->active()) {
        dialogue_.reset();
    }
    return dialogue_.get();
}

bool Session::advance(double seconds) {
    current_->world->advance(seconds);
    return change_level();
}

bool Session::change_level() {
    auto change = current_->world->take_level_change();
    if (!change) {
        return false;
    }
    dialogue_.reset();
    sim::World& from = *current_->world;
    const sim::Player* player = from.player();
    sim::Character character = player && player->character()
                                   ? *player->character()
                                   : sim::Character::from_template(rules_, "Player_" + options_.clan,
                                                                   options_.female ? 0 : 1);
    Map* to = find(change->map);
    const bool fresh = !to;
    if (fresh) {
        try {
            to = &load(change->map);
        } catch (const std::exception& e) {
            // The taxi and the sewer map ("taxi", "sewer_map") are travel
            // screens, not maps; they come with the UI.
            const std::string message = std::string("level change failed: ") + e.what() + "\n";
            if (options_.output) {
                options_.output(message);
            } else {
                std::fputs(message.c_str(), stdout);
            }
            return false;
        }
    }
    enter(*to);
    if (fresh) {
        to->world->start(false);
    } else {
        to->world->revisit();
    }
    to->world->arrive(*change, std::move(character));
    ++level_changes_;
    return true;
}

} // namespace openbl::game
