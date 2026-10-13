#include "openbl/game/session.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/pickle.hpp"
#include "openbl/formats/sav.hpp"
#include "openbl/formats/save_state.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/player.hpp"

#include <cctype>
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

namespace {

// A saved record's name, "m_iVAttributesBase[ v_attribute_strength ]", as
// the character field it holds: "base_strength" (or "strength" for the
// current values).
std::optional<std::string> sheet_field(std::string_view record) {
    for (const std::string_view kind : {"m_iVAttributes", "m_iVAbilities", "m_iVDisciplines"}) {
        if (!record.starts_with(kind)) {
            continue;
        }
        record.remove_prefix(kind.size());
        const bool base = record.starts_with("Base[");
        if (!base && !record.starts_with("Current[")) {
            return std::nullopt;
        }
        const auto open = record.find("[ v_");
        const auto close = record.find(" ]");
        if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
            return std::nullopt;
        }
        std::string_view name = record.substr(open + 4, close - open - 4); // "attribute_strength"
        const auto underscore = name.find('_');
        if (underscore == std::string_view::npos) {
            return std::nullopt;
        }
        name.remove_prefix(underscore + 1);
        return (base ? "base_" : "") + std::string(name);
    }
    return std::nullopt;
}

// A pickled value as a Python 2 literal; nullopt for kinds G never holds.
std::optional<std::string> python_literal(const formats::PickleValue& v) {
    using Kind = formats::PickleValue::Kind;
    switch (v.kind) {
    case Kind::Int:
        return std::to_string(v.integer);
    case Kind::Bool:
        return v.boolean ? "1" : "0";
    case Kind::None:
        return "None";
    case Kind::Float: {
        char buf[40];
        std::snprintf(buf, sizeof(buf), "%.17g", v.real);
        return std::string(buf);
    }
    case Kind::String: {
        std::string out = "'";
        for (const unsigned char c : v.text) {
            if (c == '\\' || c == '\'') {
                out += '\\';
                out += static_cast<char>(c);
            } else if (c >= 32 && c < 127) {
                out += static_cast<char>(c);
            } else {
                char hex[8];
                std::snprintf(hex, sizeof(hex), "\\x%02x", c);
                out += hex;
            }
        }
        return out + "'";
    }
    default:
        return std::nullopt;
    }
}

bool identifier(std::string_view s) {
    if (s.empty() || std::isdigit(static_cast<unsigned char>(s.front()))) {
        return false;
    }
    for (const char c : s) {
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '_') {
            return false;
        }
    }
    return true;
}

} // namespace

std::array<float, 2> Session::load_save(std::span<const std::byte> data) {
    const formats::SaveFile sav = formats::parse_sav(data);
    const formats::SaveField* map_field = sav.field("mapName");
    if (!map_field || map_field->as_string().empty()) {
        throw std::runtime_error("the save names no map");
    }
    const std::string map = map_name(map_field->as_string());
    const formats::SaveEmbeddedFile* file = nullptr;
    for (const auto& f : sav.files) {
        if (formats::iequals(f.name, map + ".HL1")) {
            file = &f;
        }
    }
    if (!file) {
        throw std::runtime_error("the save has no state for its map " + map);
    }
    const formats::SaveState saved = formats::parse_save_state(file->data);
    const formats::SaveEntity* player = nullptr;
    for (const auto& e : saved.entities) {
        if (e.classname == "player") {
            player = &e;
        }
    }
    if (!player) {
        throw std::runtime_error("the save has no player");
    }

    // The character sheet, base values before current ones.
    sim::Character character(rules_);
    std::optional<formats::Vec3> feet;
    std::array<float, 2> view{0.0f, 0.0f};
    for (const bool base : {true, false}) {
        for (const formats::SaveStruct& s : player->data) {
            for (const formats::SaveRecord& r : s.fields) {
                const auto field = sheet_field(r.name);
                const auto value = r.as_int();
                if (field && value && field->starts_with("base_") == base) {
                    character.set_field(*field, *value);
                }
            }
        }
    }
    for (const formats::SaveStruct& s : player->data) {
        for (const formats::SaveRecord& r : s.fields) {
            if (r.name == "m_vecAbsOrigin") {
                feet = r.as_vec3();
            } else if (r.name == "pl") {
                for (const formats::SaveStruct& n : r.nested) {
                    for (const formats::SaveRecord& f : n.fields) {
                        if (f.name == "v_angle") {
                            if (const auto a = f.as_vec3()) {
                                view = {(*a)[0], (*a)[1]};
                            }
                        }
                    }
                }
            }
        }
    }

    scripts_->bind(nullptr);
    current_ = nullptr;
    dialogue_.reset();
    maps_.clear();
    Map& m = load(map);
    m.world->set_player_character(std::move(character));
    enter(m);
    m.world->start(false);
    sim::Player& p = m.world->spawn_player();
    if (feet && !p.teleport(*m.world, *feet)) {
        std::fprintf(stderr, "load: no room for the player where the save has it\n");
    }

    // The scripts' global variables: the first pickle of the Python block.
    if (!saved.python_pickles.empty()) {
        const formats::PickleValue g = formats::parse_pickle(saved.python_pickles.front());
        for (const auto& [key, value] : g.dict) {
            const auto literal = python_literal(value);
            if (key.kind == formats::PickleValue::Kind::String && identifier(key.text) && literal) {
                scripts_->exec("G." + key.text + " = " + *literal);
            }
        }
    }
    return view;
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
