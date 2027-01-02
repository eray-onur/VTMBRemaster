#include "openbl/core/load_progress.hpp"
#include "openbl/game/map_fixes.hpp"
#include "openbl/game/nav_build.hpp"
#include "openbl/game/player_body.hpp"
#include "openbl/game/saves.hpp"
#include "openbl/game/session.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/npc.hpp"

#include "openbl/formats/dlg.hpp"
#include "openbl/formats/pickle.hpp"
#include "openbl/formats/sav.hpp"
#include "openbl/formats/save_state.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/sim/scripted.hpp"
#include "openbl/sim/advancement.hpp"
#include "openbl/sim/damage.hpp"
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

bool starts_over(std::string_view map) {
    const std::string name = map_name(map);
    return name.starts_with("sp_endsequences") || name == "sp_epilogue";
}

Session::Session(const vfs::GameFileSystem& files, SessionOptions options)
    : files_(files), options_(std::move(options)), rules_(sim::Rules::load(files)), group_rules_(files) {
    if (options_.mod_settings) {
        group_rules_.set_settings(*options_.mod_settings);
    }
    core::LoadProgress::within(1, 3);
    // Checks the clan now rather than at the first map.
    (void)sim::Character::from_template(rules_, "Player_" + options_.clan, options_.female ? 0 : 1);
    scripts_ = std::make_unique<script::PythonHost>(script::read_from(files_), options_.output,
                                                    files_.played_folder(),
                                                    options_.script_files ? options_.script_files() : nullptr);
    scripts_->set_mod_settings([this](std::string_view mod, std::string_view key) { return mod_settings().value(mod, key); });
    mod_events_ = std::make_unique<ModEvents>(files_, *scripts_, options_.output);
}

void Session::set_mod_settings(vfs::ModSettings settings) {
    group_rules_.set_settings(std::move(settings));
    for (const auto& map : maps_) {
        if (map->world) {
            map->world->take_group_rules();
        }
    }
    mod_events_->set_settings(mod_settings());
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

Session::Map& Session::load(std::string_view name, const formats::KvNode* saved) {
    using Stage = core::LoadProgress::Stage;
    core::LoadProgress::enter(Stage::Map);
    const std::string path = "maps/" + map_name(name) + ".bsp";
    vfs::GameFileSystem::MapPatchNotes notes;
    const auto data = files_.read_map(path, notes);
    // What the mods' changes to its entities could not do (docs/MODS.md#maps).
    for (const auto& p : notes.problems) {
        const std::string message = "mods: " + p.path + ": " + files_.mods()[p.mod].id + "'s patch: " + p.message + "\n";
        if (options_.output) {
            options_.output(message);
        } else {
            std::fputs(message.c_str(), stdout);
        }
    }
    if (!data) {
        throw std::runtime_error("map not found: " + path);
    }
    auto map = std::make_unique<Map>();
    map->name = path.substr(5, path.size() - 9);
    map->bsp = std::make_unique<formats::BspFile>(formats::parse_bsp(*data));
    // What the reader left out of it (detail props of another version).
    for (const std::string& note : map->bsp->notes) {
        const std::string message = "map: " + path + ": " + note + "\n";
        if (options_.output) {
            options_.output(message);
        } else {
            std::fputs(message.c_str(), stdout);
        }
    }
    core::LoadProgress::within(1, 2);
    // The original's slips in the map that change play (docs/ORIGINAL_ISSUES.md).
    apply_map_fixes(map->name, *map->bsp);
    // Where the mods changed its nodes, its graph follows them
    // (docs/formats/ai_graphs.md#rebuilding).
    if (const auto patched = files_.patched_maps(); std::find(patched.begin(), patched.end(), path) != patched.end()) {
        if (const auto graph = follow_nav_nodes(*map->bsp, files_, map->name)) {
            const std::string text = formats::write_ain(graph->graph);
            const auto* bytes = reinterpret_cast<const std::byte*>(text.data());
            files_.set_derived("maps/graphs/" + map->name + ".ain", std::vector<std::byte>(bytes, bytes + text.size()));
            const std::string message =
                "mods: " + path + ": its node graph made again for its nodes: " + std::to_string(graph->nodes_new) +
                " new or moved, " + std::to_string(graph->nodes_gone) + " gone, " + std::to_string(graph->links_made) +
                " links made, " + std::to_string(graph->links_gone) + " gone with their nodes" +
                (graph->links_closed ? ", " + std::to_string(graph->links_closed) + " no longer walked" : std::string()) + "\n";
            if (options_.output) {
                options_.output(message);
            } else {
                std::fputs(message.c_str(), stdout);
            }
        }
    }
    if (saved) {
        sim::World::arrange_for_save(*map->bsp, *saved);
    }
    map->world = std::make_unique<sim::World>(*map->bsp, scripts_.get());
    map->world->set_rules(&rules_);
    map->world->set_map_name(map->name);
    if (!group_rules_.empty()) {
        map->world->set_group_rules(&group_rules_, map->name);
    }
    if (mod_events_->any()) {
        map->world->set_telling(true);
        map->world->set_rulings({[this, world = map->world.get()](sim::EntityId target) { return mod_events_->may_use(*world, target); },
                                 [this](sim::EntityId victim, sim::EntityId attacker, float points, int bits) {
                                     return mod_events_->change_damage(victim, attacker, points, bits);
                                 }});
    }
    core::LoadProgress::enter(Stage::Collision);
    map->world->load_prop_collision(files_);
    core::LoadProgress::enter(Stage::Start);
    map->world->set_files(&files_);
    if (options_.on_new_world) {
        options_.on_new_world(*map->world);
    }
    if (Map* there = saved ? find(map->name) : nullptr) {
        map->asleep = std::move(there->asleep);
        *there = std::move(*map); // In its place among those visited.
        return *there;
    }
    maps_.push_back(std::move(map));
    return *maps_.back();
}

void Session::wake(Map& map) {
    if (!map.world) {
        load(map.name, &*map.asleep);
    }
    const auto globals = scripts_->saved_globals();
    enter(map);
    map.world->start(false);
    map.world->load_state(*map.asleep);
    map.asleep.reset();
    if (scripts_->saved_globals() != globals) {
        scripts_->restore_globals(globals);
    }
}

void Session::enter(Map& map) {
    current_ = &map;
    scripts_->bind(map.world.get());
    if (const std::string_view level = map.world->entity(0)->value("levelscript"); !level.empty()) {
        scripts_->load_level(level);
    }
}

void Session::patch(const Map& map) {
    if (map.world->entity(0)->value("levelscript").empty()) {
        return;
    }
    // Only where there is one: the original runs it blindly, and prints a
    // NameError on nearly every map.
    std::string name = map.name + "_patch";
    std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    scripts_->exec("if globals().has_key('" + name + "'): " + name + "()");
}

void Session::dress_player(sim::World& world) {
    sim::Player* p = world.player();
    if (const sim::Character* c = p ? p->character() : nullptr; c && world.rules()) {
        if (const std::string model = player_model_name(*world.rules(), *c, c->armor_index()); !model.empty()) {
            p->set_value("model", model);
        }
    }
}

void Session::start(std::string_view name) {
    start(name, sim::Character::from_template(rules_, "Player_" + options_.clan, options_.female ? 0 : 1));
}

void Session::start(std::string_view name, sim::Character character) {
    play_time_ = 0;
    mod_events_->rest();
    scripts_->bind(nullptr);
    current_ = nullptr;
    maps_.clear();
    saved_maps_.clear();
    loaded_ = {};
    Map& map = load(name);
    map.world->set_player_character(std::move(character));
    enter(map);
    map.world->start(true);
    // The player exists before the map's start-up outputs run, as in the game,
    // and spends experience by AutoLevel as it spawns (a loaded save does not).
    if (sim::Character* c = map.world->spawn_player().character()) {
        sim::auto_level(*c);
    }
    dress_player(*map.world);
    patch(map);
    // (The box of character creation: the character comes later.)
    mod_events_->start_game(*map.world, map.name, mod_settings(), map.name != "sp_genesisdevice_1");
}

namespace {

// A loaded game says if the cops are after the player, as an arrival does (0x101707c0).
// *OpenBL's:* one saved in Elysium with a weapon out or a discipline in
// force, as OpenBL before 2027 allowed, has them put away and ended.
void loaded_area(sim::World& world) {
    if (sim::in_elysium(world)) {
        sim::area_changed(world);
    }
    sim::announce_cops(world);
}

} // namespace

void Session::give_player_character(sim::Character character) {
    sim::Player& player = current_->world->spawn_player();
    player.set_character(std::move(character));
    if (sim::Character* c = player.character()) {
        sim::auto_level(*c);
    }
    dress_player(*current_->world);
    mod_events_->character_made();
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
struct SavedEntityView {
    std::int32_t id = -1; // Its slot in the save's entity table.
    sim::SavedFields fields;
    std::string name;       // Lowercase, for matching.
    std::string exact_name; // As saved.
    std::string model;      // Normalised; empty if not saved.
    formats::Vec3 origin{};
    formats::Vec3 angles{};
    bool matched = false;
};

// Makes again an entity made while playing, from what the save has of it:
// a loose item (owned by no one: the player's are in its inventory, and an
// NPC's go with the NPC), an NPC from the maker whose NPCType and
// NPCTargetname it bears (spawn_from_maker: the maker's template), or a
// physics prop (a broken prop's parts). kNoEntity for the rest
// (player_manager and the engine's own, NPCs without a maker).
sim::EntityId create_saved(sim::World& world, const std::string& classname, const SavedEntityView& s) {
    const auto pairs_of = [&] {
        formats::BspEntityPairs pairs;
        pairs.emplace_back("classname", classname);
        if (!s.exact_name.empty()) {
            pairs.emplace_back("targetname", s.exact_name);
        }
        char buf[96];
        std::snprintf(buf, sizeof(buf), "%g %g %g", s.origin[0], s.origin[1], s.origin[2]);
        pairs.emplace_back("origin", buf);
        std::snprintf(buf, sizeof(buf), "%g %g %g", s.angles[0], s.angles[1], s.angles[2]);
        pairs.emplace_back("angles", buf);
        if (!s.model.empty()) {
            pairs.emplace_back("model", s.model);
        }
        if (const int skin = sim::saved_int(s.fields, "m_nSkin")) {
            pairs.emplace_back("skin", std::to_string(skin));
        }
        return pairs;
    };
    if (classname.starts_with("item_")) {
        if (sim::saved_int(s.fields, "m_hOwnerEntity", -1) >= 0) {
            return sim::kNoEntity;
        }
        const sim::EntityId id = world.create(pairs_of());
        world.spawn(id);
        return id;
    }
    if (classname.starts_with("npc_")) {
        for (const sim::EntityId maker : world.find_by_class("npc_maker*")) {
            const sim::Entity* m = world.entity(maker);
            if (m && !m->removed() && formats::iequals(m->value("NPCType"), classname) &&
                formats::iequals(m->value("NPCTargetname"), s.exact_name)) {
                return sim::spawn_from_maker(world, maker, true);
            }
        }
        return sim::kNoEntity;
    }
    if (classname == "prop_physics" && !s.model.empty()) {
        const sim::EntityId id = world.create(pairs_of());
        world.spawn(id);
        return id;
    }
    return sim::kNoEntity;
}

// Returns the world's entity for each saved slot restored or made again.
std::map<std::int32_t, sim::EntityId> restore_entities(sim::World& world, const formats::SaveState& saved,
                                                       LoadedEntities& out) {
    std::map<std::int32_t, sim::EntityId> by_saved_id;
    std::map<std::string, std::vector<SavedEntityView>> by_class;
    for (const formats::SaveEntity& e : saved.entities) {
        if (e.classname.empty() || e.classname == "player") {
            continue;
        }
        SavedEntityView s;
        s.id = e.id;
        s.fields = sim::saved_fields(e);
        if (const auto it = s.fields.find("m_iName"); it != s.fields.end()) {
            s.exact_name = it->second->as_string();
            s.name = lower(s.exact_name);
        }
        s.origin = sim::saved_vec3(s.fields, "m_vecAbsOrigin").value_or(formats::Vec3{});
        s.angles = sim::saved_vec3(s.fields, "m_angAbsRotation").value_or(formats::Vec3{});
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
    const auto ids_out_of = [&](sim::EntityId world_id, std::int32_t saved_id) { by_saved_id[saved_id] = world_id; };
    for (const auto& [classname, ids] : map_by_class) {
        const auto found = by_class.find(classname);
        if (found == by_class.end()) {
            continue;
        }
        std::vector<SavedEntityView>& sv = found->second;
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
                sv[j].matched = true;
                ids_out_of(ids[i], sv[j].id);
                ++out.restored;
                ++i;
                ++j;
            } else if (at(i + 1, j) >= at(i, j + 1)) {
                ++i;
            } else {
                ++j;
            }
        }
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
    // The saved entities the map does not have were made while playing.
    for (auto& [classname, sv] : by_class) {
        for (SavedEntityView& s : sv) {
            if (s.matched) {
                continue;
            }
            ++out.unmatched_saved;
            if (const sim::EntityId id = create_saved(world, classname, s); id != sim::kNoEntity) {
                if (sim::Entity* e = world.entity(id)) {
                    e->restore(world, s.fields);
                }
                by_saved_id[s.id] = id;
                ++out.created;
            } else {
                out.left_out.push_back(s.exact_name.empty() ? classname : classname + " " + s.exact_name);
            }
        }
    }
    // The dead: an NPC whose m_lifeState is not 0 (1 dying, 2 dead; the
    // test saves' one, quick02's thug_1, is dying, in its death sequence,
    // m_NPCState 7, Dead) has its sheet spent, so it lies dead where it is.
    // Not OnDeath again: what that set off is in the save already.
    for (const auto& [classname, sv] : by_class) {
        if (!classname.starts_with("npc_")) {
            continue;
        }
        for (const SavedEntityView& s : sv) {
            const auto it = by_saved_id.find(s.id);
            if (it == by_saved_id.end() || sim::saved_int(s.fields, "m_lifeState") == 0) {
                continue;
            }
            if (sim::Character* c = world.character(it->second)) {
                c->set("Health", c->current("Max_Health"));
                ++out.dead;
            }
        }
    }
    return by_saved_id;
}

std::int32_t int_of(std::span<const std::byte> data) {
    std::int32_t v = 0;
    if (data.size() >= 4) {
        std::memcpy(&v, data.data(), 4);
    }
    return v;
}

std::string text_of(std::span<const std::byte> data) {
    std::string s(reinterpret_cast<const char*>(data.data()), data.size());
    if (const auto end = s.find('\0'); end != std::string::npos) {
        s.resize(end);
    }
    return s;
}

// The i32s of an array field (m_iAmmo, m_iMagazineCurAmts).
// The keys a saved keyring holds (CItemGKeyring's m_KeyList, entries of a
// class name and a print name, 96 characters each: vampire.dll 0x10407c40).
// No test save has a key on it, so how the list is nested is not known: the
// class names are looked for in all the ring's own bytes.
std::vector<std::string> saved_keys(const formats::SaveEntity& ring) {
    std::vector<std::string> out;
    const auto look = [&](std::span<const std::byte> data) {
        constexpr std::string_view kKey = "item_k_";
        const std::string_view text(reinterpret_cast<const char*>(data.data()), data.size());
        for (std::size_t at = text.find(kKey); at != std::string_view::npos; at = text.find(kKey, at + 1)) {
            std::size_t end = at;
            while (end < text.size() && (std::isalnum(static_cast<unsigned char>(text[end])) || text[end] == '_')) {
                ++end;
            }
            out.emplace_back(text.substr(at, end - at));
        }
    };
    const auto walk = [&](const auto& self, const std::vector<formats::SaveStruct>& structs) -> void {
        for (const formats::SaveStruct& s : structs) {
            for (const formats::SaveRecord& r : s.fields) {
                look(r.data);
                self(self, r.nested);
            }
        }
    };
    walk(walk, ring.data);
    look(ring.trailing);
    return out;
}

std::vector<std::int32_t> ints_of(std::span<const std::byte> data) {
    std::vector<std::int32_t> out(data.size() / 4);
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = int_of(data.subspan(4 * i, 4));
    }
    return out;
}

// The journal's quests in a saved m_QuestList: an i32 count, then per
// quest "uv", 1, and "elems", the ASSIGNED_QUEST struct's records: szTitle,
// idxQuestTable (the quest's place in the game's own table), idxState (the
// current state's place among the quest's states, 0 first: left out at 0),
// iOrder (the journal's), bIsDirty (vampire.dll 0x10580c08).
struct SavedQuest {
    std::string title;
    int state_index = 0;
    int order = 0;
    bool dirty = false; // New: green in the journal until seen.
};

std::vector<SavedQuest> saved_quests(std::span<const std::byte> data, const std::vector<std::string>& tokens) {
    std::vector<SavedQuest> out;
    if (data.size() <= 4) {
        return out;
    }
    for (const auto& [name, body] : formats::packed_records(data.subspan(4), tokens)) {
        if (name != "elems") {
            continue;
        }
        SavedQuest q;
        for (const auto& [field, value] : formats::packed_records(body, tokens)) {
            if (field == "szTitle") {
                q.title = text_of(value);
            } else if (field == "idxState") {
                q.state_index = int_of(value);
            } else if (field == "iOrder") {
                q.order = int_of(value);
            } else if (field == "bIsDirty") {
                q.dirty = !value.empty() && std::to_integer<int>(value[0]) != 0;
            }
        }
        if (!q.title.empty()) {
            out.push_back(std::move(q));
        }
    }
    return out;
}

// The save's event queue: the inputs and Python statements still to fire.
// A PEvent's m_flFireTime is seconds from the save (the engine writes its
// times relative to the clock), its target m_iTarget by name (or
// m_pEntTarget, an entity slot) with m_iTargetInput, its parameter
// m_VariantValue (a variant_t's iszVal, iVal, flVal, bVal or vecVal), its
// m_pActivator and m_pCaller slots; a statement is m_pPyObj {u8 1, i32
// length, text} with m_qeType 1.
void queue_saved_events(sim::World& world, const formats::SaveState& saved,
                        const std::map<std::int32_t, sim::EntityId>& ids, LoadedEntities& out) {
    const auto entity_of = [&](const formats::SaveRecord& r) {
        const auto it = ids.find(r.as_int().value_or(-1));
        return it == ids.end() ? sim::kNoEntity : it->second;
    };
    for (const formats::SaveStruct& s : saved.event_queue) {
        if (s.name != "PEvent") {
            continue;
        }
        double delay = 0;
        std::string target, input, parameter, statement;
        sim::EntityId activator = sim::kNoEntity, caller = sim::kNoEntity;
        for (const formats::SaveRecord& r : s.fields) {
            if (r.name == "m_flFireTime") {
                delay = r.as_float().value_or(0.0f);
            } else if (r.name == "m_iTarget") {
                target = r.as_string();
            } else if (r.name == "m_iTargetInput") {
                input = r.as_string();
            } else if (r.name == "m_pEntTarget" && target.empty()) {
                if (const sim::Entity* e = world.entity(entity_of(r))) {
                    target = e->targetname();
                }
            } else if (r.name == "m_pActivator") {
                activator = entity_of(r);
            } else if (r.name == "m_pCaller") {
                caller = entity_of(r);
            } else if (r.name == "m_VariantValue") {
                auto records = formats::packed_records(r.data, saved.tokens);
                if (records.empty() && r.data.size() > 4) {
                    records = formats::packed_records(std::span(r.data).subspan(4), saved.tokens);
                }
                for (const auto& [field, value] : records) {
                    char buf[64];
                    if (field == "iszVal") {
                        parameter = text_of(value);
                    } else if (field == "iVal") {
                        parameter = std::to_string(int_of(value));
                    } else if (field == "flVal" && value.size() == 4) {
                        float f = 0;
                        std::memcpy(&f, value.data(), 4);
                        std::snprintf(buf, sizeof(buf), "%g", static_cast<double>(f));
                        parameter = buf;
                    } else if (field == "bVal" && !value.empty()) {
                        parameter = value[0] != std::byte{0} ? "1" : "0";
                    } else if (field == "vecVal" && value.size() == 12) {
                        float v[3];
                        std::memcpy(v, value.data(), 12);
                        std::snprintf(buf, sizeof(buf), "%g %g %g", static_cast<double>(v[0]),
                                      static_cast<double>(v[1]), static_cast<double>(v[2]));
                        parameter = buf;
                    }
                }
            } else if (r.name == "m_pPyObj" && r.data.size() >= 5) {
                const auto length = static_cast<std::size_t>(std::max(int_of(std::span(r.data).subspan(1, 4)), 0));
                statement = text_of(std::span(r.data).subspan(5, std::min(length, r.data.size() - 5)));
            }
        }
        if (!statement.empty()) {
            world.queue_script(statement, delay, {activator, caller});
        } else if (!target.empty() && !input.empty()) {
            world.queue_input(target, input, parameter, delay, activator, caller);
        } else {
            continue;
        }
        ++out.events;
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
    // per quest given, at its idxState-th state (saved_quests). The states
    // up to it were reached and their awards paid (the experience is in the
    // sheet), so they pay no more.
    std::vector<std::int32_t> ammo_carried; // m_iAmmo: rounds by ammo type.
    // The discipline the right button uses and its power (m_iLastDiscipline,
    // its place in stats.txt's Disciplines; m_iLastDiscTgtMode, from 0 and
    // left out of the save when 0).
    int last_discipline = -1, last_power = 0;
    for (const formats::SaveStruct& s : player->data) {
        for (const formats::SaveRecord& r : s.fields) {
            if (r.name == "m_iLastDiscipline") {
                last_discipline = r.as_int().value_or(-1);
            } else if (r.name == "m_iLastDiscTgtMode") {
                last_power = r.as_int().value_or(0);
            } else if (r.name == "m_Local") {
                // The hotkeys (m_Local's m_iHotkeyTypes and m_iHotkeyData,
                // ten ints each; docs/UI.md#hotkeys).
                std::array<std::int32_t, 10> types{}, values{};
                bool any = false;
                for (const formats::SaveStruct& n : r.nested) {
                    for (const formats::SaveRecord& f : n.fields) {
                        const bool t = f.name == "m_iHotkeyTypes", d = f.name == "m_iHotkeyData";
                        if ((t || d) && f.data.size() >= 40) {
                            auto& into = t ? types : values;
                            for (std::size_t i = 0; i < 10; ++i) {
                                std::uint32_t v = 0;
                                for (std::size_t b = 0; b < 4; ++b) {
                                    v |= static_cast<std::uint32_t>(std::to_integer<std::uint8_t>(f.data[4 * i + b])) << (8 * b);
                                }
                                into[i] = static_cast<std::int32_t>(v);
                            }
                            any = true;
                        }
                    }
                }
                if (any) {
                    character.set_saved_hotkeys(types, values);
                }
            } else if (r.name == "netname") {
                character.player_name = r.as_string();
            } else if (r.name == "m_iMoney") {
                character.money = r.as_int().value_or(0);
            } else if (r.name == "m_iCurrQuestLogArea") {
                const int area = r.as_int().value_or(0);
                if (area >= 0 && area < static_cast<int>(formats::kQuestRegions.size())) {
                    character.quest_region = formats::kQuestRegions[static_cast<std::size_t>(area)];
                }
            } else if (r.name == "m_QuestList") {
                for (const SavedQuest& q : saved_quests(r.data, saved.tokens)) {
                    const formats::Quest* quest = rules_.quest(q.title);
                    if (!quest || quest->states.empty()) {
                        continue;
                    }
                    const std::size_t index =
                        std::min(static_cast<std::size_t>(std::max(q.state_index, 0)), quest->states.size() - 1);
                    character.quests[quest->title] = quest->states[index].id;
                    if (q.order > 0) {
                        character.quest_order[quest->title] = q.order;
                    }
                    if (q.dirty) {
                        character.quests_new.insert(quest->title);
                    }
                    for (std::size_t i = 0; i <= index; ++i) {
                        character.awarded.insert(quest->title + "/" + std::to_string(quest->states[i].id));
                    }
                }
            } else if (r.name == "m_iAmmo") {
                ammo_carried = ints_of(r.data);
            }
        }
    }
    if (const std::string name = character.discipline_at(last_discipline); !name.empty()) {
        character.selected_discipline = name;
        character.selected_level = std::max(last_power, 0) + 1;
    }

    // What it carries: the items the player owns (m_hOwnerEntity is the
    // owner's slot in the entity table), each m_iItemCount of it (at least
    // one); a gun's magazine (m_iMagazineCurAmts, its first) and the rounds
    // carried for it (m_iAmmo by its ammo type, m_iAmmoTypes' first;
    // written to the engine's fields, no test save carries any).
    for (const auto& e : saved.entities) {
        if (!e.classname.starts_with("item_")) {
            continue;
        }
        const sim::SavedFields fields = sim::saved_fields(e);
        if (sim::saved_int(fields, "m_hOwnerEntity", -1) != player->id) {
            continue;
        }
        character.add_item(e.classname, std::max(1, sim::saved_int(fields, "m_iItemCount")));
        if (formats::iequals(e.classname, sim::kKeyring)) {
            for (const std::string& key : saved_keys(e)) {
                character.add_item(key);
            }
        }
        if (const formats::SaveRecord* mags = e.field("m_iMagazineCurAmts")) {
            if (const auto v = ints_of(mags->data); !v.empty() && v[0] >= 0) {
                character.magazines[e.classname] = v[0];
            }
        }
        if (const formats::SaveRecord* types = e.field("m_iAmmoTypes")) {
            if (const auto v = ints_of(types->data);
                !v.empty() && v[0] >= 0 && static_cast<std::size_t>(v[0]) < ammo_carried.size()) {
                character.ammo[e.classname] = ammo_carried[static_cast<std::size_t>(v[0])];
            }
        }
    }

    // The armour worn: m_hActiveIArmor, the slot of the armour item it
    // carries (-1: none).
    if (const formats::SaveRecord* worn = player->field("m_hActiveIArmor")) {
        if (const auto slot = worn->as_int(); slot && *slot >= 0) {
            for (const auto& e : saved.entities) {
                if (e.id == *slot && e.classname.starts_with("item_a_")) {
                    character.wear(e.classname);
                }
            }
        }
    }

    // What is in hand, what was before it and the melee weapon last held
    // (m_hActiveWeapon, m_hLastWeapon, m_hLastMeleeWeapon: slots again).
    const auto weapon_at = [&](std::string_view field) -> sim::Character::InHand {
        const formats::SaveRecord* r = player->field(field);
        const auto slot = r ? r->as_int() : std::nullopt;
        for (const auto& e : saved.entities) {
            if (!slot || *slot < 0 || e.id != *slot) {
                continue;
            }
            const auto def = rules_.item_defs.find(e.classname);
            if (def == rules_.item_defs.end() || formats::iequals(e.classname, "item_w_unarmed")) {
                break; // The empty hands.
            }
            const bool melee = def->second.type.starts_with("weapon_melee") || e.classname.starts_with("item_w_claws");
            return {melee ? 1 : 2, e.classname};
        }
        return {};
    };
    character.hands.now = weapon_at("m_hActiveWeapon");
    character.hands.last = weapon_at("m_hLastWeapon");
    if (const auto melee = character.hands.now.kind == 1 ? character.hands.now : weapon_at("m_hLastMeleeWeapon");
        melee.kind == 1) {
        character.hands.melee = melee.item;
    }

    // Every map the save holds: this one now, the others as level changes
    // enter them.
    saved_maps_.clear();
    for (const auto& f : sav.files) {
        if (f.name.size() > 4 && formats::iequals(f.name.substr(f.name.size() - 4), ".HL1")) {
            saved_maps_[lower(f.name.substr(0, f.name.size() - 4))] = f.data;
        }
    }

    mod_events_->rest();
    scripts_->bind(nullptr);
    current_ = nullptr;
    dialogue_.reset();
    maps_.clear();
    Map& m = load(map);
    character.take_clan_flags();
    m.world->set_player_character(std::move(character));
    enter(m);
    m.world->start(false);
    loaded_ = {};
    std::map<std::int32_t, sim::EntityId> ids = restore_entities(*m.world, saved, loaded_);
    sim::Player& p = m.world->spawn_player();
    if (feet && !p.teleport(*m.world, *feet)) {
        std::fprintf(stderr, "load: no room for the player where the save has it\n");
    }
    ids[player->id] = p.id();
    queue_saved_events(*m.world, saved, ids, loaded_);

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
    dress_player(*m.world);
    patch(m);
    loaded_area(*m.world);
    mod_events_->load_game(*m.world, m.name, mod_settings(), nullptr);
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
    formats::KvNode& mods = formats::add_block(root, "mods");
    for (const vfs::ModInfo& mod : files_.mods()) {
        formats::add_value(mods, mod.id, mod.version);
    }
    formats::KvNode& g = formats::add_block(root, "G");
    for (auto& [name, literal] : scripts_->saved_globals()) {
        formats::add_value(g, name, literal);
    }
    mod_events_->save(root);
    formats::KvNode& maps = formats::add_block(root, "maps");
    for (const auto& m : maps_) {
        if (m->asleep) {
            maps.children.push_back(*m->asleep); // As the save it came from has it.
            continue;
        }
        formats::KvNode& world = formats::add_block(maps, m->name);
        m->world->save_state(world);
    }
    return formats::write_state_tree(root);
}

std::array<float, 2> Session::load_game(std::string_view text) {
    auto root = formats::read_state_tree(text);
    if (!root || root->key != "OpenBLSave") {
        throw std::runtime_error("not an OpenBL save");
    }
    if (const int version = static_cast<int>(formats::number_of(*root, "version")); version != kSaveVersion) {
        throw std::runtime_error("OpenBL save version " + std::to_string(version) + " (this build reads " +
                                 std::to_string(kSaveVersion) + ")");
    }
    mod_changes_ = saved_mod_changes(*root, files_.mods());
    const auto maps = std::find_if(root->children.begin(), root->children.end(),
                                   [](const formats::KvNode& n) { return n.is_block && n.key == "maps"; });
    const std::string current = map_name(formats::value_of(*root, "map"));
    if (maps == root->children.end() || current.empty()) {
        throw std::runtime_error("OpenBL save without maps");
    }
    mod_events_->rest();
    scripts_->bind(nullptr);
    current_ = nullptr;
    dialogue_.reset();
    maps_.clear();
    saved_maps_.clear();
    loaded_ = {};
    play_time_ = formats::number_of(*root, "play_time");
    // The map the player is in as it was: built and started as a loaded
    // game, then given its state. The others wait for a level change to enter
    // them: built all at once, each one visited made every load of the game
    // longer, by about 0.1 s.
    for (formats::KvNode& saved : maps->children) {
        const std::string name = saved.is_block ? map_name(saved.key) : std::string();
        if (name.empty() || find(name)) {
            continue;
        }
        if (!files_.exists("maps/" + name + ".bsp")) {
            throw std::runtime_error("map not found: maps/" + name + ".bsp");
        }
        auto map = std::make_unique<Map>();
        map->name = name;
        map->asleep = std::move(saved);
        maps_.push_back(std::move(map));
    }
    Map* now = find(current);
    if (!now) {
        throw std::runtime_error("OpenBL save's current map " + current + " is not among its maps");
    }
    wake(*now);
    if (const formats::KvNode* g = formats::block_of(*root, "G")) {
        std::vector<std::pair<std::string, std::string>> literals;
        for (const formats::KvNode& v : g->children) {
            literals.emplace_back(v.key, v.value);
        }
        scripts_->restore_globals(literals);
    }
    dress_player(*now->world);
    patch(*now);
    // Restored as a loaded game, not a level change: logic_auto fires
    // OnMapLoad only with spawnflag 2, switches keep their state.
    now->world->revisit(false);
    // (Saves made before 2027-01-02 have nobody in the scripts' list of the
    // dead: those of this map at least are put there.)
    now->world->mark_all_dead();
    loaded_area(*now->world);
    mod_events_->load_game(*now->world, now->name, mod_settings(), &*root);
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
    if (!e || !e->talks() || e->removed()) {
        return false;
    }
    if (const sim::Character* c = current_->world->character(npc); c && sim::dead(*c)) {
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
    // The NPC turns to face where the player stands (vampire.dll's
    // StartDialog, 0x102c0270: LookAtEntity sets the ideal yaw once),
    // unless its spawnflag 8 keeps it as it faces.
    turning_.reset();
    // One a scripted_sequence has (docs/scripting/scripted_sequences.md):
    // the script lets it go, unless it cannot be interrupted; then the NPC
    // talks as the script has it, and does not turn.
    bool scripted = false;
    if (const auto* n = dynamic_cast<const sim::Npc*>(e); n && n->script() != sim::kNoEntity) {
        if (auto* s = dynamic_cast<sim::ScriptedSequence*>(current_->world->entity(n->script()))) {
            if (s->interruptible()) {
                s->cancel(*current_->world);
            } else {
                scripted = true;
            }
        }
    }
    const bool stays = scripted || (static_cast<int>(e->number("spawnflags", 0.0f)) & 8) != 0;
    if (const sim::Player* player = current_->world->player(); player && !stays) {
        const formats::Vec3 from = e->position();
        const formats::Vec3 to = player->feet();
        if (to[0] != from[0] || to[1] != from[1]) {
            turning_.emplace(npc, std::atan2(to[1] - from[1], to[0] - from[0]) * 57.29577951308232f);
        }
    }
    end_dialogue();
    dialogue_ = std::make_unique<Dialogue>(std::move(file), *current_->world, *scripts_, npc, std::move(voices));
    if (!dialogue_->active()) {
        dialogue_.reset();
        turning_.reset();
        return false;
    }
    talker_ = npc;
    mod_events_->talk(npc, true);
    // The player is held (0x10178280: 0x1015ef40, m_bIsImmobilized) and the
    // conversation's shot takes the player's camera (0x1017d020 sets it on
    // the camera there is): a map's shot running is gone. Not one the map
    // began after it asked for the conversation, in the same step: it comes
    // after the conversation's own in the original too, and takes the camera
    // (the Mandarin on the Fu lab's monitor, 0.01 s later: one step at 30
    // frames a second, and two at 120).
    if (!keep_shot_) {
        current_->world->shot_replaced();
    }
    if (sim::Player* p = current_->world->player()) {
        p->immobile = true;
    }
    const sim::Player* player = current_->world->player();
    current_->world->entity(npc)->fire_output(*current_->world, "OnDialogBegin", player ? player->id() : sim::kNoEntity);
    turn_talker(0.1);
    return true;
}

void Session::end_dialogue() {
    if (talker_ != sim::kNoEntity && current_) {
        mod_events_->talk(talker_, false);
        if (sim::Entity* e = current_->world->entity(talker_); e && !e->removed()) {
            const sim::Player* player = current_->world->player();
            e->fire_output(*current_->world, "OnDialogEnd", player ? player->id() : sim::kNoEntity);
        }
        // The player's camera is deleted, whichever shot it runs (a map's
        // StartShot may have taken it over), and the player let go
        // (CDialog::Release, 0x100e5240, calls the player's 0x10178400).
        current_->world->drop_shot();
    }
    talker_ = sim::kNoEntity;
    dialogue_.reset();
}

void Session::turn_talker(double seconds) {
    if (!turning_ || !dialogue()) {
        turning_.reset();
        return;
    }
    sim::Entity* e = current_->world->entity(turning_->first);
    if (!e || e->removed()) {
        turning_.reset();
        return;
    }
    const float want = turning_->second;
    float diff = std::fmod(want - e->yaw(), 360.0f);
    diff += diff > 180.0f ? -360.0f : diff < -180.0f ? 360.0f : 0.0f;
    const float step = kTalkTurnSpeed * static_cast<float>(std::max(seconds, 0.0));
    if (std::abs(diff) <= step) {
        e->face(*current_->world, want);
        turning_.reset();
    } else {
        e->face(*current_->world, e->yaw() + (diff > 0.0f ? step : -step));
    }
}

const formats::CameraShot* Session::camera_shot(std::string_view name, bool strict) {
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
    // A file's path stands for its base name (vampire.dll's SetShot,
    // 0x1006e130): "vdata/CameraShots/DialogDefaultWoman.txt" is the shot
    // DialogDefaultWoman. Gary.txt's only shot is Gary_Left, so "Gary" is
    // found nowhere.
    std::string base(name);
    if (formats::normalize_game_path(base).ends_with(".txt")) {
        base = base.substr(base.find_last_of("/\\") + 1);
        base.resize(base.size() - 4);
    }
    name = base;
    for (const std::string_view n : {name, strict ? name : std::string_view("DialogDefault")}) {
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
        end_dialogue();
    }
    return dialogue_.get();
}

bool Session::advance(double seconds) {
    play_time_ += std::max(seconds, 0.0);
    // The player's disciplines run out as the player's time passes: under
    // Celerity faster than the world's.
    if (sim::Player* p = current_->world->player(); p && p->character()) {
        p->character()->paired = p->feeding() != sim::kNoEntity;
        p->character()->sync_equip_effects(); // The occult items carried.
        sim::ease_celerity(*p->character(), std::max(seconds, 0.0) * sim::celerity_rate(*p->character()));
        sim::run_disciplines(*p->character(), std::max(seconds, 0.0) * sim::celerity_rate(*p->character()),
                             current_->world->allow_renewables());
        sim::discipline_acts(*current_->world, *p);
    }
    scripts_->next_frame();
    current_->world->advance(seconds);
    // A map's camera_cinematic that names no shot makes no camera and holds
    // nobody (0x10070470 gives up; 0x10070780 warns and returns). Every
    // shot the shipped maps name is there.
    if (sim::World& w = *current_->world; w.shot_serial() != shot_checked_) {
        if (const auto& shot = w.cinematic_shot(); shot && !camera_shot(shot->shot, true)) {
            const sim::Entity* cam = w.entity(shot->camera);
            const std::string name(cam ? cam->targetname() : std::string_view{});
            std::printf("camera_cinematic %s: no shot named %s\n", name.c_str(), shot->shot.c_str());
            w.cancel_shot();
        }
        shot_checked_ = w.shot_serial();
    }
    if (turning_) {
        turn_talker(seconds);
    }
    // A conversation an NPC starts (StartPlayerDialog), unless one is on:
    // at once, or once it has walked up to the player (approach).
    sim::World& w = *current_->world;
    // Within `reach` of `goal` across the ground, and within kDialogHeight
    // of it up or down (TASK_WAIT_FOR_MOVEMENT's test, 0x102f2ea0).
    const auto near = [&](sim::EntityId npc, const formats::Vec3& goal, float reach) {
        const sim::Entity* e = w.entity(npc);
        if (!e) {
            return true;
        }
        // (A unit's slack: a walker stops within half a unit past its reach,
        // game::npc_walk_to.)
        const formats::Vec3 a = e->position();
        return std::hypot(a[0] - goal[0], a[1] - goal[1]) <= reach + 1.0f &&
               std::abs(a[2] - goal[2]) <= kDialogHeight;
    };
    // (One hidden since it asked, by a ScriptHide in the same step, has no
    // think left to walk up or talk with: sim::Entity's StartPlayerDialog.)
    // The input drops it while the player talks with someone, or the NPC is
    // busy with a discipline (0x1029ef80: [player+0xfe8], IsBusyWithDiscipline;
    // NO_DIALOG_PERSISTENT is will_talk 0 here, which the input never got past).
    if (const auto request = w.take_dialogue_request();
        request && !dialogue() && !(w.entity(request->npc) && w.entity(request->npc)->hidden()) &&
        !w.npc_busy_with_discipline(request->npc)) {
        const sim::Entity* talker = w.entity(request->npc);
        const float reach = talker ? dialog_reach(*talker) : 0.0f;
        const sim::Player* player = w.player();
        if (walk_ups_ && request->approach && talker && player && !near(request->npc, player->feet(), reach)) {
            const formats::Vec3 a = talker->position(), b = player->feet();
            const bool walk = std::hypot(a[0] - b[0], a[1] - b[1]) < request->distance;
            approach_ = Approach{request->npc, request->distance, reach, b, walk, w.time(), 1e30f, w.time()};
        } else {
            approach_.reset();
            waiting_talk_ = WaitingTalk{request->npc, w.time(), w.cinematic_shot() && w.shot_serial() != request->shot};
        }
    }
    // One still fighting: the request is a schedule (0x102ae750), which runs
    // from the NPC's next think, its state chosen anew first. So one whose
    // last enemy just died, that death asking for the conversation (Stephen
    // at Prelude II's gas station), is out of its fight by then and talks.
    if (waiting_talk_ && (!w.perception().fighting(waiting_talk_->npc) || dialogue() ||
                          w.time() - waiting_talk_->since > kThinkWait)) {
        const sim::EntityId npc = waiting_talk_->npc;
        keep_shot_ = waiting_talk_->shot_since && waiting_talk_->since == w.time();
        waiting_talk_.reset();
        if (!dialogue()) {
            start_npc_dialogue(npc);
        }
        keep_shot_ = false;
    }
    if (approach_) {
        const sim::Entity* e = w.entity(approach_->npc);
        if (dialogue() || !e || e->removed() || e->hidden() || !e->talks() ||
            (w.character(approach_->npc) && sim::dead(*w.character(approach_->npc)))) {
            approach_.reset();
        } else {
            // *OpenBL's:* after a player who has gone off, farther from the
            // spot than it talks from: the original's goes to where they
            // stood as it set off, and talks from there, wherever they are
            // by then (a passer-by of hw_hub_1 spoke up at the place the
            // player had left ten seconds before: the owner's report).
            if (const sim::Player* player = w.player(); player && !approach_->blocked) {
                const formats::Vec3 feet = player->feet();
                if (std::hypot(feet[0] - approach_->goal[0], feet[1] - approach_->goal[1]) > approach_->reach) {
                    approach_->goal = feet;
                    approach_->followed = true;
                    approach_->nearest = 1e30f;
                    approach_->since = w.time();
                }
                if (approach_->followed && near(approach_->npc, feet, approach_->reach)) {
                    approach_->goal = feet;
                }
            }
            const formats::Vec3 a = e->position(), b = approach_->goal;
            const float d = std::hypot(a[0] - b[0], a[1] - b[1]);
            if (!approach_->blocked && d < approach_->nearest - 8.0f) {
                approach_->nearest = d;
                approach_->nearest_at = w.time();
            }
            if (near(approach_->npc, b, approach_reach()) || w.time() - approach_->since > kApproachGiveUp ||
                w.time() - approach_->nearest_at > kApproachStall) {
                end_approach();
            }
        }
    }
    // What happened, to the mods' scripts; one may ask for a level change too.
    mod_events_->deliver(w, play_time_);
    return change_level();
}

float Session::dialog_reach(const sim::Entity& npc) {
    const sim::NpcHull hull = sim::npc_hull(npc);
    return 0.5f * (hull.maxs[0] - hull.mins[0]) + kDialogDistance;
}

void Session::end_approach() {
    if (const auto a = std::exchange(approach_, std::nullopt); a && !dialogue()) {
        start_npc_dialogue(a->npc);
    }
}

void Session::approach_open() {
    if (approach_) {
        approach_->blocked = false;
    }
}

void Session::approach_blocked() {
    if (!approach_ || dialogue()) {
        return;
    }
    const sim::World& w = *current_->world;
    const sim::Entity* e = w.entity(approach_->npc);
    const sim::Player* player = w.player();
    if (!e || !player) {
        return end_approach();
    }
    formats::Vec3 eyes = e->position();
    eyes[2] += 64.0f;
    if (w.trace(eyes, player->eye(), {}, {}, sim::contents::Solid, approach_->npc).fraction >= 1.0f) {
        return end_approach();
    }
    const formats::Vec3 a = e->position();
    approach_->goal = player->feet();
    approach_->walk = std::hypot(a[0] - approach_->goal[0], a[1] - approach_->goal[1]) < approach_->distance;
    approach_->nearest = 1e30f;
    approach_->blocked = true;
}

void Session::start_npc_dialogue(sim::EntityId npc) {
    // TASK_START_PLAYER_DIALOG (0x102a4e98), both forms' last step: the
    // conversation only if the NPC will talk now (CanTalk); refused, the
    // task completes and nothing begins, the request gone.
    if (const std::string_view why = current_->world->talk_refusal(npc); !why.empty()) {
        const std::string message = "conversation not started: " + std::string(why) + "\n";
        if (options_.output) {
            options_.output(message);
        } else {
            std::fputs(message.c_str(), stdout);
        }
        return;
    }
    // The schedule the talk runs in (0x6d and 0x6e, set by the NPC's inputs
    // whatever it is doing) takes it from a scripted_sequence, one that
    // cannot be interrupted too, and turns it to the player as it talks
    // (TASK_RUN_DIALOG, 0x102ab303). OpenBL lets it go only once the
    // script's action is over: Prelude II's goth girl, asked to talk as she
    // rises from her prayer, talked on with her back to the player.
    if (const auto* n = dynamic_cast<const sim::Npc*>(current_->world->entity(npc));
        n && n->script_state() == sim::ScriptState::PostIdle) {
        if (auto* s = dynamic_cast<sim::ScriptedSequence*>(current_->world->entity(n->script()))) {
            s->release(*current_->world);
        }
    }
    start_dialogue(npc);
}

bool Session::change_level() {
    auto change = current_->world->take_level_change();
    if (!change) {
        return false;
    }
    if (std::exchange(skip_intro_, false)) {
        scripts().exec("__main__.G.Story_State=-3");
        change = sim::LevelChange{"sp_tutorial_1", "tutorial", {}};
    }
    // The mods' scripts, before the player's sheet goes along.
    if (find(change->map) || files_.exists("maps/" + map_name(change->map) + ".bsp")) {
        if (talker_ != sim::kNoEntity) {
            mod_events_->talk(talker_, false);
        }
        mod_events_->map_left(*current_->world, play_time_);
        if (options_.on_level_change) {
            options_.on_level_change();
        }
    }
    dialogue_.reset();
    waiting_talk_.reset();
    talker_ = sim::kNoEntity; // (Its id means nothing in the next map.)
    Map* const visited = find(change->map);
    const bool over = starts_over(change->map);
    const bool fresh = !visited || over;
    Map* to = visited;
    try {
        if (fresh) {
            to = &load(change->map);
        } else if (to->asleep) {
            load(to->name, &*to->asleep); // (go_to wakes it.)
        }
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
    if (over) {
        saved_maps_.erase(to->name);
    }
    go_to(*change, *to, fresh);
    if (fresh && visited) { // (Only now: it may be the map just left.)
        std::erase_if(maps_, [&](const std::unique_ptr<Map>& m) { return m.get() == visited; });
    }
    // Each arrival by a level change asks for an autosave (LevelInit,
    // vampire.dll 0x1011a94f: loading with an old level, so the first visit too).
    current_->world->request_autosave();
    return true;
}

bool Session::travel(std::string_view name, bool anew) {
    const std::string to = map_name(name);
    if (!current_ || (!find(to) && !files_.exists("maps/" + to + ".bsp"))) {
        return false;
    }
    end_dialogue();
    sim::World& from = *current_->world;
    from.free_player();
    if (sim::Player* p = from.player(); p && p->dead()) {
        p->character()->set("Health", 0);
        p->character()->set("Health_Aggravated_Dmg", 0);
    }
    from.take_level_change(); // (One asked for meanwhile.)
    from.request_level_change(to, {});
    auto change = from.take_level_change();
    if (!change) {
        return false;
    }
    change->at_start = true;
    mod_events_->map_left(from, play_time_);
    if (options_.on_level_change) {
        options_.on_level_change();
    }
    Map* const visited = find(to);
    anew = anew || starts_over(to);
    const bool fresh = anew || !visited;
    Map& next = fresh ? load(to) : *visited;
    if (anew) {
        saved_maps_.erase(next.name);
    }
    go_to(*change, next, fresh);
    if (fresh && visited) { // (Only now: it may be the map just left.)
        std::erase_if(maps_, [&](const std::unique_ptr<Map>& m) { return m.get() == visited; });
    }
    return true;
}

void Session::go_to(const sim::LevelChange& change, Map& next, bool fresh) {
    approach_.reset(); // (Who walked up or turned was of the last map.)
    turning_.reset();
    Map* const to = &next;
    sim::World& from = *current_->world;
    from.take_autosave(); // One still waiting there: the arrival asks anew.
    const sim::Player* player = from.player();
    sim::Character character = player && player->character()
                                   ? *player->character()
                                   : sim::Character::from_template(rules_, "Player_" + options_.clan,
                                                                   options_.female ? 0 : 1);
    const bool crouched = player && !player->dead() && player->going_crouched();
    const sim::Player::Cheats cheats = player ? player->cheats() : sim::Player::Cheats{};
    if (to->asleep) {
        wake(*to);
    } else {
        enter(*to);
    }
    // A map first entered since an original save was loaded comes back as
    // the save has it (load_save), its queued events once the player is in.
    std::optional<formats::SaveState> state;
    std::map<std::int32_t, sim::EntityId> ids;
    bool been_there = !fresh;
    if (fresh) {
        to->world->start(false);
        if (const auto it = saved_maps_.find(to->name); it != saved_maps_.end()) {
            state = formats::parse_save_state(it->second);
            loaded_ = {};
            ids = restore_entities(*to->world, *state, loaded_);
            saved_maps_.erase(it);
            been_there = true;
        }
    } else {
        to->world->revisit();
        to->world->mark_all_dead(); // (As load_game does.)
    }
    sim::Player& arrived = to->world->arrive(change, std::move(character), crouched);
    arrived.set_cheats(cheats); // (The original keeps the player's flags and move type.)
    if (state) {
        for (const formats::SaveEntity& e : state->entities) {
            if (e.classname == "player") {
                ids[e.id] = arrived.id();
            }
        }
        queue_saved_events(*to->world, *state, ids, loaded_);
    }
    dress_player(*to->world);
    patch(*to);
    ++level_changes_;
    mod_events_->map_entered(*to->world, to->name, !been_there);
}

} // namespace openbl::game
