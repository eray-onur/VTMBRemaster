#include "openbl/game/session.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/pickle.hpp"
#include "openbl/formats/sav.hpp"
#include "openbl/formats/save_state.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/advancement.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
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
    map->world->load_prop_collision(files_);
    map->world->set_files(&files_);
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
    start(name, sim::Character::from_template(rules_, "Player_" + options_.clan, options_.female ? 0 : 1));
}

void Session::start(std::string_view name, sim::Character character) {
    play_time_ = 0;
    scripts_->bind(nullptr);
    current_ = nullptr;
    maps_.clear();
    Map& map = load(name);
    map.world->set_player_character(std::move(character));
    enter(map);
    map.world->start(true);
    // The player exists before the map's start-up outputs run, as in the game,
    // and spends experience by AutoLevel as it spawns (a loaded save does not).
    if (sim::Character* c = map.world->spawn_player().character()) {
        sim::auto_level(*c);
    }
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

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

// Entities that move about (or are carried): matched by name and order
// alone, not by where they are.
bool may_have_moved(std::string_view classname) {
    for (const std::string_view prefix : {"npc_", "prop_", "func_", "item_", "weapon_"}) {
        if (classname.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

// The map's entities as a save has them. The original saves the map's
// entities in the order the map spawns them (those it drops at spawn, such
// as unnamed lights and info_nodes, left out), so the two lists align class
// by class: the longest run of pairs in order with the same name (and, for
// entities that stay put, the same place; and the same model). A map entity left without a pair,
// of a class the save holds at all, was removed; classes the save holds
// none of are left as they are (the engine never saves some: info_node,
// infodecal). Lights are never removed: the engine drops the unnamed ones
// at spawn, and the map's light styles do not depend on them.
LoadedEntities restore_entities(sim::World& world, const formats::SaveState& saved) {
    LoadedEntities out;
    struct Saved {
        sim::SavedFields fields;
        std::string name;
        std::string model; // Normalised; empty if not saved.
        formats::Vec3 origin{};
    };
    std::map<std::string, std::vector<Saved>> by_class;
    for (const formats::SaveEntity& e : saved.entities) {
        if (e.classname.empty() || e.classname == "player") {
            continue;
        }
        Saved s{sim::saved_fields(e), {}, {}};
        if (const auto it = s.fields.find("m_iName"); it != s.fields.end()) {
            s.name = lower(it->second->as_string());
        }
        s.origin = sim::saved_vec3(s.fields, "m_vecAbsOrigin").value_or(formats::Vec3{});
        if (const auto it = s.fields.find("m_ModelName"); it != s.fields.end()) {
            s.model = formats::normalize_game_path(it->second->as_string());
        }
        by_class[lower(e.classname)].push_back(std::move(s));
    }
    std::map<std::string, std::vector<sim::EntityId>> map_by_class;
    for (sim::EntityId id = 1; id < static_cast<sim::EntityId>(world.entity_count()); ++id) {
        const sim::Entity* e = world.entity(id);
        if (e && !e->removed() && !dynamic_cast<const sim::Player*>(e)) {
            map_by_class[lower(e->classname())].push_back(id);
        }
    }
    for (const auto& [classname, ids] : map_by_class) {
        const auto found = by_class.find(classname);
        if (found == by_class.end()) {
            continue;
        }
        const std::vector<Saved>& sv = found->second;
        const bool moves = may_have_moved(classname);
        const auto pairs = [&](std::size_t i, std::size_t j) {
            const sim::Entity* e = world.entity(ids[i]);
            if (lower(e->targetname()) != sv[j].name) {
                return false;
            }
            // The same model (a broken prop's gibs are other props).
            if (!sv[j].model.empty() && !e->value("model").empty() &&
                formats::normalize_game_path(e->value("model")) != sv[j].model) {
                return false;
            }
            if (moves || !sv[j].name.empty()) {
                return true;
            }
            const formats::Vec3 o = e->origin();
            float d = 0;
            for (int k = 0; k < 3; ++k) {
                d = std::max(d, std::abs(o[k] - sv[j].origin[k]));
            }
            return d <= 2.0f;
        };
        // Longest common subsequence.
        const std::size_t n = ids.size(), m = sv.size();
        std::vector<std::uint32_t> dp((n + 1) * (m + 1), 0);
        const auto at = [&](std::size_t i, std::size_t j) -> std::uint32_t& { return dp[i * (m + 1) + j]; };
        for (std::size_t i = n; i-- > 0;) {
            for (std::size_t j = m; j-- > 0;) {
                at(i, j) = pairs(i, j) ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
            }
        }
        std::vector<bool> matched(n, false);
        for (std::size_t i = 0, j = 0; i < n && j < m;) {
            if (pairs(i, j) && at(i, j) == at(i + 1, j + 1) + 1) {
                world.entity(ids[i])->restore(world, sv[j].fields);
                matched[i] = true;
                ++out.restored;
                ++i;
                ++j;
            } else if (at(i + 1, j) >= at(i, j + 1)) {
                ++i;
            } else {
                ++j;
            }
        }
        out.unmatched_saved += m - static_cast<std::size_t>(at(0, 0));
        if (classname == "light" || classname == "light_spot") {
            continue;
        }
        for (std::size_t i = 0; i < n; ++i) {
            if (!matched[i]) {
                world.remove(ids[i]);
                ++out.removed;
            }
        }
    }
    return out;
}

// The quest titles in a saved m_QuestList: an i32, then records {u16 size,
// u16 token, data} ("uv": the count; "elems": the ASSIGNED_QUEST structs,
// records again), the titles in their "szTitle" records.
void collect_titles(std::span<const std::byte> data, const std::vector<std::string>& tokens,
                    std::vector<std::string>& out) {
    std::size_t at = 0;
    while (at + 4 <= data.size()) {
        const auto u16 = [&](std::size_t o) {
            return static_cast<std::uint16_t>(static_cast<unsigned>(data[o]) | static_cast<unsigned>(data[o + 1]) << 8);
        };
        const std::size_t size = u16(at);
        const std::size_t token = u16(at + 2);
        if (at + 4 + size > data.size()) {
            return;
        }
        const auto body = data.subspan(at + 4, size);
        const std::string_view name = token < tokens.size() ? std::string_view(tokens[token]) : std::string_view{};
        if (name == "elems") {
            collect_titles(body, tokens, out);
        } else if (name == "szTitle") {
            std::string title(reinterpret_cast<const char*>(body.data()), body.size());
            title.resize(std::strlen(title.c_str()));
            out.push_back(std::move(title));
        }
        at += 4 + size;
    }
}

std::vector<std::string> quest_titles(std::span<const std::byte> data, const std::vector<std::string>& tokens) {
    std::vector<std::string> out;
    if (data.size() > 4) {
        collect_titles(data.subspan(4), tokens, out);
    }
    return out;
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
    play_time_ = 0; // The original's saves keep only the map's clock.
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

    // Money, and the journal's quests: m_QuestList holds an ASSIGNED_QUEST
    // per quest given (szTitle, idxQuestTable: its place in the game's own
    // quest table, iOrder: the journal's). Its state is not written while it
    // is the first (fields at zero are left out), and no test save has a
    // quest past that yet: each is taken at its first state.
    for (const formats::SaveStruct& s : player->data) {
        for (const formats::SaveRecord& r : s.fields) {
            if (r.name == "m_iMoney") {
                character.money = r.as_int().value_or(0);
            } else if (r.name == "m_QuestList") {
                for (const std::string& title : quest_titles(r.data, saved.tokens)) {
                    const formats::Quest* quest = rules_.quest(title);
                    if (quest && !quest->states.empty()) {
                        character.quests[quest->title] = quest->states.front().id;
                    }
                }
            }
        }
    }

    // What it carries: the items the player owns (m_hOwnerEntity is the
    // owner's slot in the entity table), each m_iItemCount of it (at least
    // one).
    for (const auto& e : saved.entities) {
        if (!e.classname.starts_with("item_")) {
            continue;
        }
        const sim::SavedFields fields = sim::saved_fields(e);
        if (sim::saved_int(fields, "m_hOwnerEntity", -1) == player->id) {
            character.items[e.classname] += std::max(1, sim::saved_int(fields, "m_iItemCount"));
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
    loaded_ = restore_entities(*m.world, saved);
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

namespace {

// The version of OpenBL's saves; loading refuses others.
constexpr int kSaveVersion = 1;

} // namespace

std::string Session::save_game(std::array<float, 2> view, std::string_view title) {
    formats::KvNode root;
    root.key = "OpenBLSave";
    root.is_block = true;
    formats::add_number(root, "version", kSaveVersion);
    formats::add_value(root, "title", std::string(title));
    formats::add_value(root, "map", current_ ? current_->name : std::string());
    formats::add_number(root, "pitch", view[0]);
    formats::add_number(root, "yaw", view[1]);
    formats::add_number(root, "play_time", play_time_);
    formats::KvNode& g = formats::add_block(root, "G");
    for (auto& [name, literal] : scripts_->saved_globals()) {
        formats::add_value(g, name, literal);
    }
    formats::KvNode& maps = formats::add_block(root, "maps");
    for (const auto& m : maps_) {
        formats::KvNode& world = formats::add_block(maps, m->name);
        m->world->save_state(world);
    }
    return formats::write_state_tree(root);
}

std::array<float, 2> Session::load_game(std::string_view text) {
    const auto root = formats::read_state_tree(text);
    if (!root || root->key != "OpenBLSave") {
        throw std::runtime_error("not an OpenBL save");
    }
    if (const int version = static_cast<int>(formats::number_of(*root, "version")); version != kSaveVersion) {
        throw std::runtime_error("OpenBL save version " + std::to_string(version) + " (this build reads " +
                                 std::to_string(kSaveVersion) + ")");
    }
    const formats::KvNode* maps = formats::block_of(*root, "maps");
    const std::string current = map_name(formats::value_of(*root, "map"));
    if (!maps || current.empty()) {
        throw std::runtime_error("OpenBL save without maps");
    }
    scripts_->bind(nullptr);
    current_ = nullptr;
    dialogue_.reset();
    maps_.clear();
    loaded_ = {};
    play_time_ = formats::number_of(*root, "play_time");
    // Each map as it was: built and started as a loaded game (each bound to
    // the scripts while it starts), then given its state.
    Map* now = nullptr;
    for (const formats::KvNode& saved : maps->children) {
        if (!saved.is_block) {
            continue;
        }
        Map& m = load(saved.key);
        enter(m);
        m.world->start(false);
        m.world->load_state(saved);
        if (m.name == current) {
            now = &m;
        }
    }
    if (!now) {
        throw std::runtime_error("OpenBL save's current map " + current + " is not among its maps");
    }
    enter(*now);
    if (const formats::KvNode* g = formats::block_of(*root, "G")) {
        std::vector<std::pair<std::string, std::string>> literals;
        for (const formats::KvNode& v : g->children) {
            literals.emplace_back(v.key, v.value);
        }
        scripts_->restore_globals(literals);
    }
    // Entering it, as a level change would: OnMapLoad fires again.
    now->world->revisit();
    return {static_cast<float>(formats::number_of(*root, "pitch")), static_cast<float>(formats::number_of(*root, "yaw"))};
}

void Session::print(std::string_view text) const {
    if (options_.output) {
        options_.output(text);
    } else {
        std::fwrite(text.data(), 1, text.size(), stdout);
    }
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
        const formats::Vec3 from = e->position();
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
    play_time_ += std::max(seconds, 0.0);
    // The player's disciplines run out as the player's time passes: under
    // Celerity faster than the world's.
    if (sim::Player* p = current_->world->player(); p && p->character()) {
        sim::run_disciplines(*p->character(), std::max(seconds, 0.0) * sim::celerity_rate(*p->character()));
    }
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
