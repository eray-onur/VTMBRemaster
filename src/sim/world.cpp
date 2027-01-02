#include "openbl/sim/npc.hpp"
#include "openbl/sim/world.hpp"

#include "classes.hpp"

#include "openbl/sim/advancement.hpp"
#include "openbl/sim/area.hpp"
#include "openbl/sim/camera_track.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/feeding.hpp"
#include "openbl/sim/group_rules.hpp"
#include "openbl/sim/ming_xiao.hpp"
#include "openbl/sim/npc_camera.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/sound.hpp"
#include "openbl/sim/triggers.hpp"
#include "openbl/formats/error.hpp"
#include "openbl/formats/mdl.hpp"
#include "openbl/formats/path.hpp"
#include "openbl/formats/phy.hpp"
#include "openbl/vfs/game_filesystem.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <set>
#include <sstream>

namespace openbl::sim {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    for (char& c : out) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// Case-insensitive match, with a trailing '*' matching any ending.
bool name_matches(std::string_view pattern, std::string_view name) {
    if (!pattern.empty() && pattern.back() == '*') {
        pattern.remove_suffix(1);
        return name.size() >= pattern.size() && iequals(name.substr(0, pattern.size()), pattern);
    }
    return iequals(pattern, name);
}

// The model an entity is drawn with: its own or, an item's lying about
// (the map's have none of their own), its playermodel.
std::string drawn_model(const Entity& e, const Rules* rules) {
    std::string model(e.value("model"));
    if (model.empty() && rules && e.classname().starts_with("item_")) {
        if (const auto def = rules->item_defs.find(std::string(e.classname())); def != rules->item_defs.end()) {
            model = def->second.world_model;
        }
    }
    return model;
}

// Every item and weapon lying about is a physics object, awake, in the
// debris group (CBaseCombatWeapon's Spawn, 0x10250ce0: FallInit, 0x1024f840,
// which makes the body, then SetCollisionGroup(1)): the player, NPCs and
// other items pass through it (docs/scripting/physics.md#items). Not one
// worn or held by another, nor a bomb planted, which stays where it is.
// *OpenBL's:* only one made while the map runs; the map's own stay where the
// map has them.
bool item_body(const Entity& e) {
    return e.classname().starts_with("item_") && !e.classname().starts_with("item_container") &&
           (e.created() || e.value("loose") == "1") && e.parent() == kNoEntity && e.value("parentname").empty() && e.value("planted") != "1";
}

// A safety net: a think that keeps rescheduling itself at the current time
// would otherwise never let the clock move.
constexpr std::size_t kMaxStepsPerAdvance = 1'000'000;

} // namespace

World::World(const formats::BspFile& bsp, ScriptHost* scripts)
    : bsp_(bsp), collision_(std::make_unique<Collision>(bsp)), scripts_(scripts) {
    entities_.reserve(bsp.entity_pairs.size());
    for (const formats::BspEntityPairs& pairs : bsp.entity_pairs) {
        entities_.push_back(make_entity(static_cast<EntityId>(entities_.size()), pairs));
    }

    // Switchable styles start on, unless every light using one starts dark
    // (spawnflag 1), as the lightmaps were compiled.
    std::array<bool, kLightStyleCount> seen{}, any_on{};
    for (const auto& e : entities_) {
        if (e->classname().rfind("light", 0) != 0 || e->value("style").empty()) {
            continue;
        }
        const auto style = static_cast<std::size_t>(e->number("style"));
        if (style >= kFirstSwitchableStyle && style < kLightStyleCount) {
            seen[style] = true;
            any_on[style] = any_on[style] || (e->spawnflags() & 1) == 0;
        }
    }
    for (std::size_t s = 0; s < kLightStyleCount; ++s) {
        style_on_[s] = !seen[s] || any_on[s];
    }

    // The wetness's keys (CWorld's datadesc: wetness_fadetarget, and the
    // fades, 5 and 10 seconds unless given).
    for (const auto& e : entities_) {
        if (e->classname() == "worldspawn") {
            wetness_.target = std::clamp(e->number("wetness_fadetarget"), 0.0f, 1.0f);
            wetness_.fade_in = e->number("wetness_fadein", wetness_.fade_in);
            wetness_.fade_out = e->number("wetness_fadeout", wetness_.fade_out);
            break;
        }
    }
}

World::~World() = default;

void World::arrange_for_save(formats::BspFile& bsp, const formats::KvNode& saved) {
    const std::size_t base = bsp.base_entities;
    // The entities the save made itself, and where it had those mods added.
    std::size_t first_made = static_cast<std::size_t>(-1), end = base;
    if (const formats::KvNode* entities = formats::block_of(saved, "entities")) {
        for (const formats::KvNode& state : entities->children) {
            if (formats::value_of(state, "player") == "1" || formats::block_of(state, "created")) {
                const auto id = static_cast<std::size_t>(std::strtoul(state.key.c_str(), nullptr, 10));
                first_made = std::min(first_made, id);
                end = std::max(end, id + 1);
            }
        }
    }
    std::map<std::string, std::size_t, std::less<>> places;
    if (const formats::KvNode* added = formats::block_of(saved, "added")) {
        for (const formats::KvNode& n : added->children) {
            const auto id = static_cast<std::size_t>(std::strtoul(n.value.c_str(), nullptr, 10));
            if (id >= base && id < (std::size_t{1} << 24)) {
                places[n.key] = id;
                end = std::max(end, id + 1);
            }
        }
    }
    // A save of another map file under this name knows other entities: as it
    // is, as far as that goes. (One from before "map_base" had no entities
    // of mods, so the first it made says how many the map had.)
    const double saved_base = formats::number_of(saved, "map_base", first_made == static_cast<std::size_t>(-1) ? static_cast<double>(base) : static_cast<double>(first_made));
    if (static_cast<std::size_t>(saved_base) != base || end > (std::size_t{1} << 24)) {
        return;
    }
    std::vector<formats::BspEntityPairs> now(end);
    std::move(bsp.entity_pairs.begin(), bsp.entity_pairs.begin() + static_cast<std::ptrdiff_t>(base), now.begin());
    for (std::size_t i = base; i < bsp.entity_pairs.size(); ++i) {
        formats::BspEntityPairs& pairs = bsp.entity_pairs[i];
        const auto id = std::find_if(pairs.begin(), pairs.end(), [](const auto& p) { return iequals(p.first, "openbl_id"); });
        const auto place = id == pairs.end() ? places.end() : places.find(id->second);
        if (place != places.end() && now[place->second].empty()) {
            now[place->second] = std::move(pairs);
        } else if (!pairs.empty()) {
            now.push_back(std::move(pairs)); // Added since.
        }
    }
    bsp.set_entities(std::move(now));
}

float World::wetness() const {
    const Wetness& w = wetness_;
    const bool rising = w.from < w.target;
    const float seconds = rising ? w.fade_in : w.fade_out;
    if (w.from == w.target || !(seconds > 0.0f)) {
        return w.target;
    }
    const float step = static_cast<float>(std::max(time_ - w.since, 0.0)) / seconds;
    return rising ? std::min(w.from + step, w.target) : std::max(w.from - step, w.target);
}

void World::fade_wetness(float target) {
    wetness_.from = wetness();
    wetness_.since = time_;
    wetness_.target = std::clamp(target, 0.0f, 1.0f);
}

std::unique_ptr<Entity> World::make_entity(EntityId id, formats::BspEntityPairs pairs) {
    std::string classname;
    for (const auto& [key, value] : pairs) {
        if (iequals(key, "classname")) {
            classname = lower(value);
        }
    }
    const auto& classes = entity_classes();
    std::unique_ptr<Entity> e;
    if (auto it = classes.find(classname); it != classes.end()) {
        e = it->second(id, std::move(pairs));
    } else if (classname.starts_with("item_")) {
        e = make_item(id, std::move(pairs));
    } else if (npc_character_class(classname)) {
        e = std::make_unique<Npc>(id, std::move(pairs));
    } else {
        e = std::make_unique<Entity>(id, std::move(pairs));
        ++stats_.generic_classes[classname];
    }
    // What saves compare against (its class may have changed them).
    e->initial_hidden_ = e->hidden_;
    e->initial_script_hidden_ = e->script_hidden_;
    e->initial_skin_ = e->skin_;
    e->initial_body_ = e->body_;
    stats_.outputs += e->output_count();
    stats_.entities = std::max<std::size_t>(stats_.entities, id + 1);
    return e;
}

EntityId World::create(formats::BspEntityPairs pairs) {
    // A save's, in the place kept for it; else behind all there are.
    const bool kept = restore_slot_ != kNoEntity && static_cast<std::size_t>(restore_slot_) < entities_.size();
    const auto id = kept ? restore_slot_ : static_cast<EntityId>(entities_.size());
    restore_slot_ = kNoEntity;
    auto made = make_entity(id, std::move(pairs));
    made->created_ = true;
    if (kept) {
        entities_[id] = std::move(made);
        class_lists_.clear(); // Another of its class may have stood there.
    } else {
        entities_.push_back(std::move(made));
    }
    if (iequals(entities_[id]->classname(), "viewmodel")) {
        view_models_.push_back(id); // (A save's come through here too.)
    }
    return id;
}

void World::make_view_models() {
    while (view_models_.size() < 4) {
        create({{"classname", "viewmodel"}});
    }
}

void World::spawn(EntityId id) {
    if (Entity* e = entity(id); e && !e->removed()) {
        if (const std::string_view parent = e->value("parentname"); !parent.empty()) {
            if (const auto found = find(parent); !found.empty() && found.front() != id) {
                e->parent_ = found.front();
                lay_out_solids(); // Looked at always now, should it be solid.
            }
        }
        e->spawned_ = true;
        if (e->created_) {
            give_weapons(*e);
        }
        lay_brush(*e);
        e->spawn(*this);
        if (!e->removed()) {
            e->activate(*this);
        }
        if (telling_ && e->created_ && !e->removed() && npc_character_class(e->classname())) {
            tell({Happening::Kind::Made, id, kNoEntity, 0, 0, {}});
        }
        touch();
    }
}

void World::start(bool new_game) {
    new_game_ = new_game;
    // Parents by name (the first entity so named, as Source takes).
    for (const auto& e : entities_) {
        if (const std::string_view parent = e->value("parentname"); !parent.empty()) {
            const auto found = find(parent);
            if (!found.empty() && found.front() != e->id()) {
                e->parent_ = found.front();
                lay_out_solids();
            }
        }
    }
    // Touch triggers, by their brush models.
    for (const auto& e : entities_) {
        const std::string_view model = e->value("model");
        if (auto* trigger = dynamic_cast<Trigger*>(e.get()); trigger && model.size() > 1 && model[0] == '*') {
            const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
            if (index > 0 && index < bsp_.models.size()) {
                triggers_.push_back({trigger, index});
                // Spawnflag 2: NPCs touch it. (On a trigger_changelevel the
                // flag means something else: not touched at all.)
                if ((trigger->spawnflags() & 4) && !trigger->changes_level()) {
                    mover_triggers_.push_back({trigger, index, {}});
                }
                if ((trigger->spawnflags() & 8) && !trigger->changes_level()) {
                    prop_triggers_.push_back({trigger, index, {}});
                }
                if (((trigger->spawnflags() & 2) || trigger->sees_all_npcs()) && !trigger->changes_level()) {
                    npc_triggers_.push_back({trigger, index, {}});
                }
            }
        }
    }
    // Brush entities that block: everything with a brush model but the
    // volumes (triggers, illusions, particle and fog volumes, portals).
    // A func_lod is solid (CFunc_LOD::Spawn, vampire.dll 0x10114ac0:
    // SOLID_BSP) unless its Solid key is not zero (its KeyValue, 0x10114bf0,
    // adds FSOLID_NOT_SOLID): 355 of the maps' 363 are, landings and steps
    // among them. A class the game has not is never made
    // (formats::game_class: hw_609_1's ent_angl).
    for (const auto& e : entities_) {
        const std::string_view model = e->value("model");
        const std::string& cls = e->classname();
        if (model.size() < 2 || model[0] != '*' || cls == "worldspawn" || cls.rfind("trigger_", 0) == 0 ||
            !formats::game_class(cls) || cls == "func_illusionary" || cls == "func_areaportal" ||
            cls == "func_areaportalwindow" || cls == "func_particle" || cls == "inspection_brush" ||
            cls == "func_dustmotes" ||
            cls == "func_precipitation" || (cls == "func_lod" && e->number("Solid", 0.0f) != 0.0f) ||
            cls == "func_ladder" || cls == "func_monitor" || cls == "func_occluder" ||
            (cls == "func_brush" && e->value("Solidity") == "1") ||
            (cls == "func_rotating" && (e->spawnflags() & 64)) ||
            // (CFuncKeyframedMover::Spawn, 0x10223d73: spawnflag 1 is
            // FSOLID_NOT_SOLID: the Giovanni truck, the sewer train.)
            (cls == "func_keyframed_mover" && (e->spawnflags() & 1))) {
            continue;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index > 0 && index < bsp_.models.size()) {
            solid_brushes_.emplace_back(e->id(), index);
            lay_out_solids();
        }
    }
    for (const auto& e : entities_) {
        lay_brush(*e);
    }
    for (const auto& e : entities_) {
        e->spawned_ = true;
        e->spawn(*this);
    }
    for (const auto& e : entities_) {
        if (!e->removed()) {
            e->activate(*this);
        }
    }
    touch();
}

void World::save_state(formats::KvNode& out) const {
    formats::add_number(out, "time", time_);
    formats::add_number(out, "next_order", static_cast<double>(next_order_));
    formats::add_value(out, "new_game", new_game_ ? "1" : "0");
    formats::KvNode& wet = formats::add_block(out, "wetness");
    formats::add_number(wet, "from", wetness_.from);
    formats::add_number(wet, "target", wetness_.target);
    formats::add_number(wet, "since", wetness_.since);
    std::string styles;
    for (const bool on : style_on_) {
        styles += on ? '1' : '0';
    }
    formats::add_value(out, "styles", styles);
    formats::KvNode& patterns = formats::add_block(out, "style_patterns");
    for (std::size_t s = kFirstSwitchableStyle; s < kLightStyleCount; ++s) {
        if (!style_patterns_[s].empty()) {
            formats::add_value(patterns, std::to_string(s), style_patterns_[s]);
        }
    }
    formats::KvNode& portals = formats::add_block(out, "portals");
    for (const auto& [portal, open] : portals_) {
        formats::add_value(portals, std::to_string(portal), open ? "1" : "0");
    }
    std::string touched;
    for (const TouchVolume& t : triggers_) {
        if (t.touched) {
            touched += std::to_string(t.trigger->id()) + " ";
        }
    }
    formats::add_value(out, "touched", touched);
    const auto touchers_of = [&out](const char* name, const std::vector<NpcTouchVolume>& volumes) {
        formats::KvNode& block = formats::add_block(out, name);
        for (const NpcTouchVolume& v : volumes) {
            if (!v.inside.empty()) {
                std::string ids;
                for (const EntityId id : v.inside) {
                    ids += std::to_string(id) + " ";
                }
                formats::add_value(block, std::to_string(v.trigger->id()), ids);
            }
        }
    };
    touchers_of("npc_touched", npc_triggers_);
    if (!mover_triggers_.empty()) {
        touchers_of("mover_touched", mover_triggers_);
    }
    formats::KvNode& events = formats::add_block(out, "events");
    auto queue = events_;
    while (!queue.empty()) {
        const Event& e = queue.top();
        formats::KvNode& ev = formats::add_block(events, e.script ? "script" : e.direct ? "direct_input" : "input");
        formats::add_number(ev, "time", e.time);
        formats::add_number(ev, "order", static_cast<double>(e.order));
        formats::add_value(ev, "target", e.target);
        formats::add_value(ev, "input", e.input);
        formats::add_value(ev, "parameter", e.parameter);
        formats::add_number(ev, "activator", e.activator);
        formats::add_number(ev, "caller", e.caller);
        queue.pop();
    }
    physics_.save_state(formats::add_block(out, "physics"));
    squads_.save_state(formats::add_block(out, "squads"));
    if (!converted_.empty()) {
        // Each with its debris flag and its pose (its class's own state,
        // a door's, would put it back where the class had it).
        formats::KvNode& c = formats::add_block(out, "converted");
        for (const auto& [id, debris] : converted_) {
            const Transform m = entities_[id]->motion().value_or(Transform{});
            char text[320];
            std::snprintf(text, sizeof text, "%d %g %g %g %g %g %g %g %g %g %g %g %g", debris ? 1 : 0,
                          m.translation[0], m.translation[1], m.translation[2], m.rotation[0], m.rotation[1],
                          m.rotation[2], m.rotation[3], m.rotation[4], m.rotation[5], m.rotation[6], m.rotation[7],
                          m.rotation[8]);
            formats::add_value(c, std::to_string(id), text);
        }
    }
    // What tells the map's entities apart for a load after mods changed them
    // (arrange_for_save): how many are the map's own, and where each one a
    // mod added stands.
    formats::add_number(out, "map_base", static_cast<double>(bsp_.base_entities));
    formats::KvNode& added = formats::add_block(out, "added");
    for (const auto& e : entities_) {
        if (const std::string_view name = e->created() ? std::string_view() : e->value("openbl_id"); !name.empty()) {
            formats::add_value(added, std::string(name), std::to_string(e->id()));
        }
    }
    formats::KvNode& entities = formats::add_block(out, "entities");
    for (const auto& e : entities_) {
        formats::KvNode state;
        state.key = std::to_string(e->id());
        state.is_block = true;
        const bool created = e->created();
        if (created && e.get() == player_) {
            formats::add_value(state, "player", "1");
        } else if (created) {
            formats::KvNode& from = formats::add_block(state, "created");
            for (const auto& [key, val] : e->keyvalues()) {
                formats::add_value(from, key, val);
            }
        }
        e->save_state(state);
        if (created || !state.children.empty()) {
            entities.children.push_back(std::move(state));
        }
    }
    // NPCs' sheets (those the game has looked at: fought, hurt, killed),
    // by entity id (docs/formats/openbl_saves.md).
    if (player_controller() != kNoEntity) {
        formats::add_number(out, "controller", controller_);
    }
    if (camera_[0].track != kNoEntity || camera_[1].track != kNoEntity) {
        formats::KvNode& camera = formats::add_block(out, "camera");
        static constexpr const char* kRoles[] = {"position", "target"};
        for (std::size_t role = 0; role < camera_.size(); ++role) {
            if (camera_[role].track != kNoEntity) {
                formats::KvNode& r = formats::add_block(camera, kRoles[role]);
                formats::add_number(r, "track", camera_[role].track);
                formats::add_number(r, "since", camera_[role].since);
                formats::add_number(r, "fade", camera_[role].fade);
                if (camera_[role].head) {
                    formats::add_value(r, "head", "1");
                }
            }
        }
        if (camera_restore_) {
            formats::KvNode& r = formats::add_block(camera, "restore");
            formats::add_number(r, "start", camera_restore_->start);
            formats::add_number(r, "seconds", camera_restore_->seconds);
            formats::add_number(r, "from", camera_restore_->from);
        }
    }
    if (cinematic_shot_) {
        // The player's camera, a map's shot (the original saves the camera
        // it made and the player's handle to it).
        formats::KvNode& s = formats::add_block(out, "shot");
        formats::add_number(s, "camera", cinematic_shot_->camera);
        formats::add_value(s, "name", cinematic_shot_->shot);
        static constexpr const char* kKeys[] = {"startent", "endent", "target1", "target2"};
        for (std::size_t i = 0; i < cinematic_shot_->named.size(); ++i) {
            if (cinematic_shot_->named[i] != kNoEntity) {
                formats::add_number(s, kKeys[i], cinematic_shot_->named[i]);
            }
        }
        formats::add_value(s, "draw_player", cinematic_shot_->draw_player ? "1" : "0");
        formats::add_value(s, "was_immobile", cinematic_shot_->was_immobile ? "1" : "0");
    }
    formats::KvNode& npcs = formats::add_block(out, "npcs");
    for (const auto& [id, c] : npc_characters_) {
        formats::KvNode& sheet = formats::add_block(npcs, std::to_string(id));
        c.save_state(sheet);
    }
}

void World::load_state(const formats::KvNode& in) {
    // The entities created while playing, in the order they were.
    if (const formats::KvNode* entities = formats::block_of(in, "entities")) {
        for (const formats::KvNode& state : entities->children) {
            const auto id = static_cast<EntityId>(std::strtol(state.key.c_str(), nullptr, 10));
            const bool made = formats::value_of(state, "player") == "1" || formats::block_of(state, "created");
            if (!made) {
                continue;
            }
            if (static_cast<std::size_t>(id) < entities_.size()) {
                // The place kept for it (arrange_for_save), an empty entity
                // of the map's; anything else there stays.
                if (entities_[id]->created() || !entities_[id]->keyvalues().empty()) {
                    continue;
                }
                restore_slot_ = id;
            }
            if (formats::value_of(state, "player") == "1") {
                spawn_player();
            } else if (const formats::KvNode* from = formats::block_of(state, "created")) {
                formats::BspEntityPairs pairs;
                for (const formats::KvNode& kv : from->children) {
                    pairs.emplace_back(kv.key, kv.value);
                }
                const EntityId made = create(std::move(pairs));
                if (formats::value_of(state, "unspawned") != "1") {
                    spawn(made);
                }
            }
        }
    }
    // Then the state: what starting and creating queued is dropped.
    events_ = {};
    time_ = formats::number_of(in, "time", time_);
    next_order_ = static_cast<std::uint64_t>(formats::number_of(in, "next_order", static_cast<double>(next_order_)));
    new_game_ = formats::value_of(in, "new_game") == "1";
    if (const formats::KvNode* wet = formats::block_of(in, "wetness")) {
        wetness_.from = static_cast<float>(formats::number_of(*wet, "from", wetness_.from));
        wetness_.target = static_cast<float>(formats::number_of(*wet, "target", wetness_.target));
        wetness_.since = formats::number_of(*wet, "since", wetness_.since);
    }
    for (std::string& pattern : style_patterns_) {
        pattern.clear();
    }
    if (const formats::KvNode* patterns = formats::block_of(in, "style_patterns")) {
        for (const formats::KvNode& p : patterns->children) {
            const auto style = static_cast<std::size_t>(std::strtoul(p.key.c_str(), nullptr, 10));
            if (style < kLightStyleCount) {
                style_patterns_[style] = p.value;
            }
        }
    }
    const std::string_view styles = formats::value_of(in, "styles");
    for (std::size_t s = 0; s < kLightStyleCount && s < styles.size(); ++s) {
        style_on_[s] = styles[s] == '1';
    }
    controller_ = in.find("controller") ? static_cast<EntityId>(formats::number_of(in, "controller")) : kNoEntity;
    camera_ = {};
    camera_restore_.reset();
    camera_cross_.reset();
    if (const formats::KvNode* camera = formats::block_of(in, "camera")) {
        static constexpr const char* kRoles[] = {"position", "target"};
        for (std::size_t role = 0; role < camera_.size(); ++role) {
            if (const formats::KvNode* r = formats::block_of(*camera, kRoles[role])) {
                camera_[role] = {static_cast<EntityId>(formats::number_of(*r, "track")), formats::number_of(*r, "since"),
                                 static_cast<float>(formats::number_of(*r, "fade")), formats::value_of(*r, "head") == "1"};
            }
        }
        if (const formats::KvNode* r = formats::block_of(*camera, "restore")) {
            camera_restore_ = CameraRestore{formats::number_of(*r, "start"),
                                            static_cast<float>(formats::number_of(*r, "seconds")),
                                            static_cast<float>(formats::number_of(*r, "from", 1.0))};
        }
    }
    cinematic_shot_.reset();
    if (const formats::KvNode* s = formats::block_of(in, "shot")) {
        CinematicShot shot;
        shot.camera = static_cast<EntityId>(formats::number_of(*s, "camera"));
        shot.shot = std::string(formats::value_of(*s, "name"));
        static constexpr const char* kKeys[] = {"startent", "endent", "target1", "target2"};
        for (std::size_t i = 0; i < shot.named.size(); ++i) {
            if (s->find(kKeys[i])) {
                shot.named[i] = static_cast<EntityId>(formats::number_of(*s, kKeys[i]));
            }
        }
        shot.draw_player = formats::value_of(*s, "draw_player") == "1";
        shot.was_immobile = formats::value_of(*s, "was_immobile") == "1";
        cinematic_shot_ = std::move(shot);
    }
    ++shot_serial_;
    if (const formats::KvNode* portals = formats::block_of(in, "portals")) {
        for (const formats::KvNode& p : portals->children) {
            portals_[static_cast<int>(std::strtol(p.key.c_str(), nullptr, 10))] = p.value == "1";
        }
    }
    {
        std::istringstream touched{std::string(formats::value_of(in, "touched"))};
        std::set<EntityId> ids;
        for (long id; touched >> id;) {
            ids.insert(static_cast<EntityId>(id));
        }
        for (TouchVolume& t : triggers_) {
            t.touched = ids.contains(t.trigger->id());
        }
    }
    // The NPCs in the triggers; those not listed are looked at anew. A
    // trigger whose flags an input changed since the map began is listed.
    for (const TouchVolume& t : triggers_) {
        trigger_flags_changed(*t.trigger);
    }
    moved_npcs_.clear();
    retouch_npcs_ = false;
    for (NpcTouchVolume& v : npc_triggers_) {
        v.inside.clear();
        if (const formats::KvNode* block = formats::block_of(in, "npc_touched")) {
            std::istringstream inside{std::string(formats::value_of(*block, std::to_string(v.trigger->id())))};
            for (long id; inside >> id;) {
                v.inside.push_back(static_cast<EntityId>(id));
            }
        } else {
            retouch_npcs_ = true; // A save from before NPCs touched triggers.
        }
    }
    for (NpcTouchVolume& v : mover_triggers_) {
        v.inside.clear();
        if (const formats::KvNode* block = formats::block_of(in, "mover_touched")) {
            std::istringstream inside{std::string(formats::value_of(*block, std::to_string(v.trigger->id())))};
            for (long id; inside >> id;) {
                v.inside.push_back(static_cast<EntityId>(id));
            }
        }
    }
    if (const formats::KvNode* entities = formats::block_of(in, "entities")) {
        for (const formats::KvNode& state : entities->children) {
            if (Entity* e = entity(static_cast<EntityId>(std::strtol(state.key.c_str(), nullptr, 10)))) {
                e->load_state(*this, state);
            }
        }
    }
    // Parents given or taken away as the game ran (SetParent, ClearParent:
    // send_input marks the entity), found again by the name kept.
    for (const auto& e : entities_) {
        if (e->value("_reparented") == "1") {
            const auto found = resolve(e->value("parentname"), kNoEntity, kNoEntity);
            e->parent_ = !found.empty() && found.front() != e->id() ? found.front() : kNoEntity;
            e->tied_.reset();
            lay_out_solids();
        }
    }
    // And those the Color or Alpha input changed.
    recolored_.clear();
    for (const auto& e : entities_) {
        if (e->value("_recolored") == "1") {
            recolored_.push_back(e->id());
        }
    }
    // What phys_convert made physical, made so again where it now is; then
    // the bodies where their props now lie (after the props' own state).
    if (const formats::KvNode* c = formats::block_of(in, "converted")) {
        for (const formats::KvNode& n : c->children) {
            const auto id = static_cast<EntityId>(std::strtol(n.key.c_str(), nullptr, 10));
            int debris = 0;
            Transform m;
            const int read = std::sscanf(n.value.c_str(), "%d %f %f %f %f %f %f %f %f %f %f %f %f", &debris,
                                         &m.translation[0], &m.translation[1], &m.translation[2], &m.rotation[0],
                                         &m.rotation[1], &m.rotation[2], &m.rotation[3], &m.rotation[4],
                                         &m.rotation[5], &m.rotation[6], &m.rotation[7], &m.rotation[8]);
            if (Entity* e = entity(id); e && read == 13) {
                e->set_motion(*this, m);
            }
            convert_to_physics(id, debris != 0, true);
        }
    }
    physics_.load_state(*this, formats::block_of(in, "physics"));
    squads_.load_state(*this, formats::block_of(in, "squads"));
    if (const formats::KvNode* npcs = formats::block_of(in, "npcs")) {
        for (const formats::KvNode& sheet : npcs->children) {
            if (Character* c = character(static_cast<EntityId>(std::strtol(sheet.key.c_str(), nullptr, 10)))) {
                c->load_state(sheet);
                take_group_rules(static_cast<EntityId>(std::strtol(sheet.key.c_str(), nullptr, 10)), *c);
            }
        }
    }
    if (const formats::KvNode* events = formats::block_of(in, "events")) {
        for (const formats::KvNode& ev : events->children) {
            events_.push(Event{formats::number_of(ev, "time"),
                               static_cast<std::uint64_t>(formats::number_of(ev, "order")),
                               ev.key == "script",
                               std::string(formats::value_of(ev, "target")),
                               std::string(formats::value_of(ev, "input")),
                               std::string(formats::value_of(ev, "parameter")),
                               static_cast<EntityId>(formats::number_of(ev, "activator", kNoEntity)),
                               static_cast<EntityId>(formats::number_of(ev, "caller", kNoEntity)),
                               ev.key == "direct_input"});
        }
    }
    for (std::size_t i = 0; i < entities_.size(); ++i) {
        if (!entities_[i]->removed()) {
            entities_[i]->loaded(*this);
        }
    }
    touch();
}

void World::touch_npcs() {
    if (npc_triggers_.empty() || (moved_npcs_.empty() && !retouch_npcs_ &&
                                  std::all_of(npc_triggers_.begin(), npc_triggers_.end(),
                                              [](const NpcTouchVolume& v) { return v.inside.empty(); }))) {
        moved_npcs_.clear();
        return;
    }
    // Who to look at: every NPC, or those moved.
    std::vector<EntityId> moved = std::exchange(moved_npcs_, {});
    if (std::exchange(retouch_npcs_, false)) {
        moved = ids_of<Npc>();
    }
    std::sort(moved.begin(), moved.end());
    moved.erase(std::unique(moved.begin(), moved.end()), moved.end());
    // An NPC there to touch: alive, shown.
    const auto present = [&](EntityId id) {
        const Entity* e = entity(id);
        if (!e || e->removed() || e->hidden() || !dynamic_cast<const Npc*>(e)) {
            return false;
        }
        const Character* c = character(id);
        return !(c && dead(*c));
    };
    for (std::size_t i = 0; i < npc_triggers_.size(); ++i) { // By index: touches may not add volumes, but be safe.
        Trigger& t = *npc_triggers_[i].trigger;
        const std::size_t model = npc_triggers_[i].model;
        const bool active = t.active_for_npcs();
        Transform pose = Transform::translate(t.origin());
        if (const auto carried = render_transform(t.id())) {
            pose = carried->after(pose);
        }
        // In its volume first, its filter after (finding the filter by its
        // name costs far more, and most NPCs are nowhere near).
        const auto in = [&](EntityId id) {
            if (!active || !present(id)) {
                return false;
            }
            // By its hull as it is now (Source touches by the collision
            // box, the hull's: a runner small in a pipe touches by its 6 by 6).
            const Entity& e = *entity(id);
            const formats::Vec3 p = e.position();
            const NpcHull hull = npc_hull(e);
            return collision_->trace_moved(model, pose, p, p, hull.mins, hull.maxs, contents::Any)
                       .start_solid &&
                   t.accepts(*this, id);
        };
        // Those inside: still there (touching), or gone.
        std::vector<EntityId> were = npc_triggers_[i].inside;
        for (const EntityId id : were) {
            if (in(id)) {
                t.touching(*this, id);
            } else {
                auto& inside = npc_triggers_[i].inside;
                inside.erase(std::remove(inside.begin(), inside.end(), id), inside.end());
                t.end_touch(*this, id);
            }
        }
        // Those moved: come in.
        for (const EntityId id : moved) {
            if (std::find(were.begin(), were.end(), id) == were.end() && in(id)) {
                npc_triggers_[i].inside.push_back(id);
                t.start_touch(*this, id);
            }
        }
    }
}

void World::trigger_flags_changed(Trigger& trigger) {
    const bool listed = std::any_of(npc_triggers_.begin(), npc_triggers_.end(),
                                    [&](const NpcTouchVolume& v) { return v.trigger == &trigger; });
    if (!listed && (trigger.spawnflags() & 2) && !trigger.changes_level()) {
        for (const TouchVolume& v : triggers_) {
            if (v.trigger == &trigger) {
                npc_triggers_.push_back({&trigger, v.model, {}});
                break;
            }
        }
    }
    retouch_npcs_ = true;
}

std::vector<EntityId> World::touchers(const Trigger& trigger) const {
    std::vector<EntityId> out;
    for (const TouchVolume& v : triggers_) {
        if (v.trigger == &trigger && v.touched && player_) {
            out.push_back(player_->id());
        }
    }
    for (const NpcTouchVolume& v : npc_triggers_) {
        if (v.trigger == &trigger) {
            out.insert(out.end(), v.inside.begin(), v.inside.end());
        }
    }
    return out;
}

void World::touch_props() {
    // Each body in a trigger physics objects touch (its box against the
    // volume), as NPCs touch theirs: start_touch coming in, end_touch going.
    for (NpcTouchVolume& v : prop_triggers_) {
        Trigger& t = *v.trigger;
        const bool active = t.active_for_props();
        Transform pose = Transform::translate(t.origin());
        if (const auto carried = render_transform(t.id())) {
            pose = carried->after(pose);
        }
        const auto in = [&](EntityId id) {
            const PhysicsProps::Body* b = physics_.body(id);
            const Entity* e = entity(id);
            if (!active || !b || !e || e->removed() || e->hidden() || !t.accepts(*this, id)) {
                return false;
            }
            formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (std::size_t i = 0; i < b->points.size(); ++i) {
                const formats::Vec3 c = PhysicsProps::corner(*b, i);
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], c[k]);
                    hi[k] = std::max(hi[k], c[k]);
                }
            }
            const formats::Vec3 mid{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
            const formats::Vec3 half{(hi[0] - lo[0]) * 0.5f, (hi[1] - lo[1]) * 0.5f, (hi[2] - lo[2]) * 0.5f};
            return collision_->trace_moved(v.model, pose, mid, mid, {-half[0], -half[1], -half[2]}, half, contents::Any)
                .start_solid;
        };
        const std::vector<EntityId> were = v.inside;
        for (const EntityId id : were) {
            if (in(id)) {
                t.touching(*this, id);
            } else {
                v.inside.erase(std::remove(v.inside.begin(), v.inside.end(), id), v.inside.end());
                t.end_touch(*this, id);
            }
        }
        if (!active) {
            continue;
        }
        for (EntityId id = 0; id < entities_.size(); ++id) {
            const PhysicsProps::Body* b = physics_.body(id);
            if (!b || b->asleep || std::find(were.begin(), were.end(), id) != were.end() || !in(id)) {
                continue;
            }
            v.inside.push_back(id);
            t.start_touch(*this, id);
        }
    }
}

void World::touch_mover(EntityId mover) {
    // A brush that has just moved, in a trigger moving brushes touch, as
    // NPCs touch theirs. Its box, turned with it, against the volume.
    const auto brush = std::find_if(solid_brushes_.begin(), solid_brushes_.end(),
                                    [&](const auto& b) { return b.first == mover; });
    if (brush == solid_brushes_.end() || physics_.has(mover)) {
        return; // Not solid (or moved by the physics, not pushing).
    }
    const formats::BspModel& box = bsp_.models[brush->second];
    const auto placed = [&](const Entity& e) {
        const Transform at = Transform::translate(e.origin());
        const auto moved = render_transform(e.id());
        return moved ? moved->after(at) : at;
    };
    for (NpcTouchVolume& v : mover_triggers_) {
        Trigger& t = *v.trigger;
        const Entity& e = *entity(mover);
        const bool in = t.active_for_movers() && !e.removed() && !e.hidden() &&
                        collision_->trace_moved(v.model, inverse(placed(e)).after(placed(t)), {}, {}, box.mins, box.maxs,
                                                contents::Any)
                            .start_solid &&
                        t.accepts(*this, mover);
        const auto was = std::find(v.inside.begin(), v.inside.end(), mover);
        if (in && was != v.inside.end()) {
            t.touching(*this, mover);
        } else if (in) {
            v.inside.push_back(mover);
            t.start_touch(*this, mover);
        } else if (was != v.inside.end()) {
            v.inside.erase(was);
            t.end_touch(*this, mover);
        }
    }
}

void World::advance(double seconds) {
    follow_controller();
    touch_npcs();
    // What the NPCs saw since the last step, into their squads' memories,
    // before anything reads them (openbl/sim/squads.hpp).
    squads_.advance(*this);
    // The ghoul crouchers' thinks, and the news their squads give them.
    advance_ghoul_crouchers(*this);
    const double end = time_ + std::max(seconds, 0.0);
    for (std::size_t step = 0; step < kMaxStepsPerAdvance; ++step) {
        double think_time = std::numeric_limits<double>::infinity();
        Entity* thinker = nullptr;
        for (const auto& e : entities_) {
            if (!e->removed() && e->next_think() && *e->next_think() < think_time) {
                think_time = *e->next_think();
                thinker = e.get();
            }
        }
        const double event_time = events_.empty() ? std::numeric_limits<double>::infinity() : events_.top().time;
        if (std::min(event_time, think_time) > end) {
            break;
        }
        if (event_time <= think_time) {
            const Event event = events_.top();
            events_.pop();
            time_ = std::max(time_, event.time);
            deliver(event);
        } else {
            time_ = std::max(time_, think_time);
            thinker->set_next_think(std::nullopt);
            thinker->think(*this);
            if (!mover_triggers_.empty()) {
                touch_mover(thinker->id()); // At its own steps, whatever the frame rate.
            }
        }
    }
    time_ = end;
    for (const auto& e : entities_) {
        if (!e->removed() && e->next_think()) {
            e->glide(*this);
        }
    }
    frame_seconds_ = std::max(seconds, 0.0);
    ++frames_;
    buttons_pressed_ = 0;
    touch_props();
    // Constraints that broke (docs/scripting/physics.md#constraints).
    for (const EntityId id : physics_.take_broken()) {
        if (Entity* e = entity(id); e && !e->removed()) {
            e->input(*this, "ConstraintBroken", "", kNoEntity, kNoEntity);
        }
    }
    push_characters(seconds);
    follow_controller();
    if (camera_restore_ && time_ >= camera_restore_->start + camera_restore_->seconds) {
        camera_ = {}; // The camera is the player's again.
        camera_restore_.reset();
        camera_cross_.reset();
        touch();
    }
    cut_cameras_together();
    physics_.shove_by_npcs(*this, seconds);
    physics_.set_in_fight(last_combat_ && time_ - *last_combat_ < 5.0);
    physics_.advance(*this, seconds);
    if (perception_.advance(*this, seconds)) {
        // The cameras' looks, each its own; then what they found is told,
        // in the order of their ids (openbl/sim/npc_camera.hpp).
        std::vector<EntityId> found;
        const std::vector<EntityId>& cameras = ids_of<NpcCamera>();
        for (std::size_t i = 0; i < cameras.size(); ++i) {
            if (static_cast<NpcCamera*>(entity(cameras[i]))->look(*this)) {
                found.push_back(cameras[i]);
            }
        }
        for (const EntityId id : found) {
            // OnFoundPlayer, then OnFoundEnemy, the camera the activator
            // (GatherEnemyConditions, 0x10270d24, on its new enemy).
            Entity* camera = entity(id);
            camera->fire_output(*this, "OnFoundPlayer", id);
            camera->fire_output(*this, "OnFoundEnemy", id);
            touch();
        }
    }
    acts_.expire(time_);
    reactions_.advance(*this, seconds);
    cops_.advance(*this);
    frenzy_.advance(*this);
    discipline_hits_.advance(*this);
    update_sounds(seconds); // After the cops: the music's mood follows their alert.
}

bool World::masquerade_violation(EntityId witness) {
    constexpr double kGrace = 300.0; // debug_masquerade_timer
    if (!player_ || area_type(*this) == AreaType::Combat || time_ < masquerade_grace_until_) {
        return false;
    }
    masquerade_grace_until_ = time_ + kGrace;
    player_->input(*this, "ChangeMasqueradeLevel", "1", witness, witness);
    return true;
}

void World::masquerade_changed(int level, bool violation) {
    if (violation && level >= 5) {
        // The end: the story's state 666 and the map of the execution.
        if (scripts_) {
            scripts_->run("__main__.G.Story_State=666", {});
        }
        request_level_change("sp_masquerade_1", "masq_landmark");
    }
    const auto events = find_by_class("events_world");
    if (events.empty()) {
        return;
    }
    Entity* e = entity(events.front());
    const EntityId activator = player_ ? player_->id() : kNoEntity;
    // A violation's switch falls to the first level's output for a level
    // outside 1 to 5; a redemption down to none fires the change alone.
    const int n = level >= 1 && level <= 5 ? level : violation ? 1 : 0;
    if (n != 0) {
        e->fire_output(*this, "OnMasqueradeLevel" + std::to_string(n), activator, std::to_string(level));
    }
    e->fire_output(*this, "OnMasqueradeLevelChanged", activator);
}

Entity* World::entity(EntityId id) {
    return id < entities_.size() ? entities_[id].get() : nullptr;
}

const Entity* World::entity(EntityId id) const {
    return id < entities_.size() ? entities_[id].get() : nullptr;
}

std::vector<EntityId> World::find(std::string_view name) const {
    std::vector<EntityId> out;
    if (name.empty()) {
        return out;
    }
    for (const auto& e : entities_) {
        if (!e->removed() && !e->targetname().empty() && name_matches(name, e->targetname())) {
            out.push_back(e->id());
        }
    }
    if (out.empty()) {
        for (const auto& e : entities_) {
            if (!e->removed() && name_matches(name, e->classname())) {
                out.push_back(e->id());
            }
        }
    }
    return out;
}

std::vector<EntityId> World::find_by_name(std::string_view name) const {
    std::vector<EntityId> out;
    for (const auto& e : entities_) {
        if (!name.empty() && !e->removed() && !e->targetname().empty() && name_matches(name, e->targetname())) {
            out.push_back(e->id());
        }
    }
    return out;
}

std::vector<EntityId> World::player_events() const {
    std::vector<EntityId> out = find_by_class("events_player");
    std::erase_if(out, [&](EntityId id) { return entity(id)->value("enabled") == "0"; });
    return out;
}

std::vector<EntityId> World::find_by_class(std::string_view classname) const {
    std::vector<EntityId> out;
    if (classname.empty()) {
        return out;
    }
    // An entity's class never changes: those of one are listed once, and
    // only the entities made since are looked at (asked of every frame, by
    // the HUD, the bosses' systems and the zones' among others).
    auto it = class_lists_.find(classname);
    if (it == class_lists_.end()) {
        it = class_lists_.emplace(std::string(classname), ClassIds{}).first;
    }
    ClassIds& c = it->second;
    for (; c.cast < entities_.size(); ++c.cast) {
        if (name_matches(classname, entities_[c.cast]->classname())) {
            c.ids.push_back(static_cast<EntityId>(c.cast));
        }
    }
    for (const EntityId id : c.ids) {
        if (!entities_[id]->removed()) {
            out.push_back(id);
        }
    }
    return out;
}

std::vector<EntityId> World::resolve(std::string_view target, EntityId activator, EntityId caller) const {
    auto alive = [&](EntityId id) {
        const Entity* e = entity(id);
        return e && !e->removed() ? std::vector<EntityId>{id} : std::vector<EntityId>{};
    };
    if (iequals(target, "!self") || iequals(target, "!caller")) {
        return alive(caller);
    }
    if (iequals(target, "!activator")) {
        return alive(activator);
    }
    if (iequals(target, "!player")) {
        return player_ ? alive(player_->id()) : std::vector<EntityId>{};
    }
    if (iequals(target, "!playercontroller")) {
        // The controller NPC or nobody, never the player (FindEntityProcedural, 0x100f7460).
        return alive(player_controller());
    }
    if (!target.empty() && target.front() == '!') {
        return {};
    }
    return find(target);
}

void World::queue_input(std::string_view target, std::string_view input, std::string_view parameter, double delay,
                        EntityId activator, EntityId caller) {
    events_.push({time_ + std::max(delay, 0.0), next_order_++, false, std::string(target), std::string(input),
                  std::string(parameter), activator, caller});
}

void World::queue_direct_input(std::string_view target, std::string_view input, std::string_view parameter,
                               double delay, EntityId activator, EntityId caller) {
    events_.push({time_ + std::max(delay, 0.0), next_order_++, false, std::string(target), std::string(input),
                  std::string(parameter), activator, caller, true});
}

void World::queue_script(std::string_view statement, double delay, const ScriptContext& context) {
    events_.push({time_ + std::max(delay, 0.0), next_order_++, true, {}, std::string(statement), {},
                  context.activator, context.caller});
}

void World::cancel_pending(EntityId caller) {
    std::vector<Event> kept;
    while (!events_.empty()) {
        if (events_.top().caller != caller) {
            kept.push_back(events_.top());
        }
        events_.pop();
    }
    for (Event& e : kept) {
        events_.push(std::move(e));
    }
}

void World::deliver(const Event& event) {
    if (event.script) {
        ++stats_.scripts;
        if (trace_) {
            trace_({time_, true, kNoEntity, {}, event.input, {}, event.caller, scripts_ != nullptr});
        }
        if (scripts_) {
            scripts_->run(event.input, {event.caller, event.activator});
        }
        return;
    }
    const auto targets = resolve(event.target, event.activator, event.caller);
    if (targets.empty() && trace_) {
        trace_({time_, false, kNoEntity, event.target, event.input, event.parameter, event.caller, false});
    }
    for (EntityId id : targets) {
        send_input(id, event.input, event.parameter, event.activator, event.caller, event.target, !event.direct);
    }
}

bool World::fire_input(EntityId target, std::string_view input, std::string_view parameter, EntityId activator,
                       EntityId caller, std::string_view named) {
    return send_input(target, input, parameter, activator, caller, named, true);
}

bool World::call_input(EntityId target, std::string_view input, std::string_view parameter, EntityId activator,
                       EntityId caller, std::string_view named) {
    return send_input(target, input, parameter, activator, caller, named, false);
}

bool World::send_input(EntityId target, std::string_view input, std::string_view parameter, EntityId activator,
                       EntityId caller, std::string_view named, bool accept) {
    Entity* e = entity(target);
    if (!e || e->removed()) {
        return false;
    }
    ++stats_.inputs;
    // CBaseEntity::AcceptInput (0x100abc90) asks first whether the entity is
    // hidden (0x100b5190: m_bScriptHidden, +0xf4) and, if so, drops all but
    // ScriptUnhide: Q_strnicmp(input, "ScriptUnhide", strlen(input)), so
    // without case, and a shorter name ScriptUnhide begins with passes too.
    // la_hub_1's doors into the Ventrue tower send ChangeNow to both
    // trig_LA_to_1 and the endgame's trig_LA_to_1b, hidden until then.
    constexpr std::string_view kUnhide = "ScriptUnhide";
    const bool unhide = input.size() <= kUnhide.size() && iequals(input, kUnhide.substr(0, input.size()));
    if (accept && e->script_hidden() && !unhide) {
        if (trace_) {
            TraceEntry t{time_, false, target, named.empty() ? std::string_view(e->targetname()) : named, input,
                         parameter, caller, true};
            t.ignored = true;
            trace_(t);
        }
        return true;
    }
    // Made physical by phys_convert: a simple physics object now, with the
    // inputs every entity has (its own class's are gone).
    bool handled = converted(target)
                       ? e->common_input(*this, input, parameter, activator)
                       : e->input(*this, input, parameter, activator, caller) ||
                             e->common_input(*this, input, parameter, activator);
    // CBaseEntity's SetParent and ClearParent (vampire.dll 0x100ad030,
    // 0x100ad100), for every class that has none of its own: from where it
    // is now the entity rides the one named, or stands free of the one it
    // rode. A name nothing has changes nothing (the original's "has bad
    // parent"). The name is kept, and a mark for load_state, which finds
    // the parent again.
    if (!handled && (iequals(input, "SetParent") || iequals(input, "ClearParent"))) {
        EntityId parent = kNoEntity;
        bool ok = true;
        if (iequals(input, "SetParent")) {
            const std::vector<EntityId> found = resolve(parameter, activator, caller);
            parent = found.empty() ? kNoEntity : found.front();
            ok = parent != kNoEntity;
            int depth = 0;
            for (EntityId up = parent; ok && up != kNoEntity && depth < 16; ++depth) {
                const Entity* above = entity(up);
                ok = above && up != target; // Not itself, nor one that rides it.
                up = above ? above->parent() : kNoEntity;
            }
            if (!ok) {
                std::fprintf(stderr, "Entity %s(%s) has bad parent %s\n", std::string(e->classname()).c_str(),
                             e->targetname().c_str(), std::string(parameter).c_str());
            }
        }
        if (ok && parent != e->parent_) {
            const std::optional<Transform> now = carried_transform(target);
            const std::optional<Transform> carried = parent != kNoEntity ? carrying_transform(parent) : std::nullopt;
            e->parent_ = parent;
            e->tied_.reset();
            lay_out_solids();
            e->set_motion(*this, carried ? inverse(*carried).after(now.value_or(Transform{})) : now);
            e->set_value("parentname", parent == kNoEntity                       ? std::string()
                                       : player_ && parent == player_->id() ? std::string("!player")
                                                                            : std::string(entity(parent)->targetname()));
            e->set_value("_reparented", "1");
            note_moved(target);
            touch();
        }
        handled = true;
    }
    // CBaseEntity's Color and Alpha (0x100ac920, 0x100ac810), for every
    // class that has none of its own: the render colour's three bytes, or
    // its fourth (0 to 255), kept as the entity's rendercolor and
    // renderamt. recolored() lists them for the drawing, which reads them
    // for sprites (docs/scripting/engine_census.md#color-and-alpha).
    if (!handled && (iequals(input, "Color") || iequals(input, "Alpha"))) {
        if (iequals(input, "Color")) {
            int r = 0, g = 0, b = 0;
            std::sscanf(std::string(parameter).c_str(), "%d %d %d", &r, &g, &b);
            e->set_value("rendercolor", std::to_string(std::clamp(r, 0, 255)) + " " + std::to_string(std::clamp(g, 0, 255)) +
                                            " " + std::to_string(std::clamp(b, 0, 255)));
        } else {
            e->set_value("renderamt", std::to_string(std::clamp(std::atoi(std::string(parameter).c_str()), 0, 255)));
        }
        if (e->value("_recolored") != "1") {
            e->set_value("_recolored", "1");
            recolored_.push_back(target);
        }
        touch();
        handled = true;
    }
    if (!handled) {
        ++stats_.unhandled;
        ++stats_.unhandled_inputs[lower(e->classname()) + "." + std::string(input)];
    }
    if (trace_) {
        trace_({time_, false, target, named.empty() ? std::string_view(e->targetname()) : named, input, parameter,
                caller, handled});
    }
    return handled;
}

void World::remove(EntityId id) {
    if (Entity* e = entity(id); e && !e->removed_) {
        physics_.note_riders(*this, id);
        e->removed_ = true;
        e->next_think_.reset();
        physics_.remove(id); // Its body goes with it (a prop broken, a gib faded out).
        // A track or an NPC the camera was on: the player's handle to it is
        // dead, and with neither role left the view is the player's
        // (the weight, 0x1017d900, is 0 with both handles dead).
        for (CameraRole& role : camera_) {
            if (role.track == id) {
                role = {};
            }
        }
        if (camera_[0].track == kNoEntity && camera_[1].track == kNoEntity) {
            camera_restore_.reset();
            camera_cross_.reset();
        }
        touch();
    }
}

EntityId World::player_controller() const {
    const Entity* e = entity(controller_);
    return e && !e->removed() ? controller_ : kNoEntity;
}

EntityId World::create_player_controller() {
    if (const EntityId has = player_controller(); has != kNoEntity) {
        return has;
    }
    // CBasePlayer::GetControllerNPC (0x10161a70): where the player stands,
    // facing as it faces, with its model, not drawn; its Spawn (0x103a4510)
    // names it.
    Player& player = spawn_player();
    const formats::Vec3 feet = player.feet();
    formats::BspEntityPairs pairs;
    pairs.emplace_back("classname", "npc_VPlayerController");
    pairs.emplace_back("targetname", "playercontroller");
    pairs.emplace_back("origin", std::to_string(feet[0]) + " " + std::to_string(feet[1]) + " " + std::to_string(feet[2]));
    pairs.emplace_back("angles", "0 " + std::to_string(player.facing()) + " 0");
    pairs.emplace_back("model", std::string(player.value("model")));
    pairs.emplace_back("spawnflags", "4");
    pairs.emplace_back("StartHidden", "1");
    controller_ = create(std::move(pairs));
    // Not drawn, but not ScriptHidden: it takes the scripts' inputs
    // (sm_hub_1's !playercontroller,SetBodyAsCameraTarget).
    entities_[controller_]->script_hidden_ = false;
    spawn(controller_);
    // The player stands where it stood, still: its commands are dropped from
    // now on, so a run would never end. One caught in a jump or a fall comes
    // down with the controller, which the original lets fall (spawnflag 4)
    // and Npc::settle has put on the floor: the player hung in the air
    // through the warrens' Tzimisce scene (the owner's report).
    player.follow(*this, entities_[controller_]->position(), player.facing());
    touch();
    return controller_;
}

void World::remove_player_controller() {
    if (const EntityId has = player_controller(); has != kNoEntity) {
        follow_controller(); // The player takes its place (0x101618e0).
        remove(has);
        // A mark may sit a hair inside the floor (sp_giovanni_5's perch):
        // the player is lifted clear of it, to walk again.
        if (player_) {
            player_->teleport(*this, player_->feet());
            update_touches();
        }
    }
    controller_ = kNoEntity;
}

void World::follow_controller() {
    const Entity* npc = entity(player_controller());
    if (!npc || !player_) {
        return;
    }
    const formats::Vec3 at = npc->position();
    const formats::Vec3 feet = player_->feet();
    if (at[0] != feet[0] || at[1] != feet[1] || at[2] != feet[2] || npc->yaw() != player_->facing()) {
        player_->follow(*this, at, npc->yaw());
        update_touches();
        touch();
    }
}

float World::camera_weight() const {
    // Coming from the player's view (the position track's time, else the
    // target's), and going back to it.
    const CameraRole& role = camera_[0].track != kNoEntity ? camera_[0] : camera_[1];
    float w = role.fade > 0 ? std::clamp(static_cast<float>((time_ - role.since) / role.fade), 0.0f, 1.0f) : 1.0f;
    if (camera_restore_) {
        const float left = 1.0f - static_cast<float>((time_ - camera_restore_->start) / camera_restore_->seconds);
        w = camera_restore_->from * std::clamp(left, 0.0f, 1.0f);
    }
    return w;
}

void World::cut_cameras_together() {
    // One map's tracks keep to their own times (0x100cc6d3).
    if (iequals(map_name_, "sp_endsequences_b")) {
        return;
    }
    for (const std::size_t role : {std::size_t{1}, std::size_t{0}}) {
        const auto* track = dynamic_cast<const CameraKey*>(entity(camera_[role].track));
        auto* other = dynamic_cast<CameraKey*>(entity(camera_[1 - role].track));
        if (track && other && track->has_cut(role == 1)) {
            other->cut_ahead(*this, role == 0);
        }
    }
}

bool World::camera_track_running() const {
    const auto* track = dynamic_cast<const CameraKey*>(entity(camera_[0].track));
    return track && track->running();
}

std::optional<World::CameraOverride> World::camera_override() const {
    if (camera_[0].track == kNoEntity && camera_[1].track == kNoEntity) {
        return std::nullopt;
    }
    CameraOverride out;
    if (const auto* track = dynamic_cast<const CameraKey*>(entity(camera_[0].track))) {
        if (const auto at = track->sample(*this, false, time_)) {
            out.position = at->position;
            out.fov = at->fov;
            out.roll = at->roll;
        }
    }
    out.target = camera_target_point(camera_[1].track, camera_[1].head);
    if (camera_cross_ && out.target) {
        // From the target before, as the view's own blend goes (w²(3 - 2w)).
        const float f = static_cast<float>((time_ - camera_cross_->start) / camera_cross_->seconds);
        if (f < 1.0f) {
            const float w = std::max(f, 0.0f) * std::max(f, 0.0f) * (3.0f - 2.0f * std::max(f, 0.0f));
            const formats::Vec3 from = camera_target_point(camera_cross_->from, camera_cross_->head).value_or(camera_cross_->held);
            for (std::size_t i = 0; i < 3; ++i) {
                (*out.target)[i] = from[i] + ((*out.target)[i] - from[i]) * w;
            }
        }
    }
    out.weight = camera_weight();
    return out;
}

std::optional<formats::Vec3> World::camera_target_point(EntityId id, bool head) const {
    const Entity* e = entity(id);
    if (!e || e->removed()) {
        return std::nullopt;
    }
    if (const auto* track = dynamic_cast<const CameraKey*>(e)) {
        const auto at = track->sample(*this, true, time_);
        return at ? std::optional(at->position) : std::nullopt;
    }
    // An NPC (CBaseCombatCharacter::GetCameraTargetPosition, 0x103320b0):
    // the middle of its box, or its head (there the head's bone; here its
    // eyes' height standing).
    const bool upright = npc_solid_class(e->classname()) || id == controller_;
    const float height = !upright ? 8.0f : head ? 64.0f : kNpcHullMaxs[2] * 0.5f;
    const formats::Vec3 p = e->position();
    return formats::Vec3{p[0], p[1], p[2] + height};
}

void World::look_camera_at(EntityId npc, bool head, float fade) {
    const Entity* e = entity(npc);
    if (!e || e->removed()) {
        return;
    }
    // As a track takes the role (the player's side is the same function,
    // 0x1017d460): from the player's view over the fade; from another
    // target the look crosses to it over the fade.
    const bool from_player = camera_[0].track == kNoEntity && camera_[1].track == kNoEntity;
    fade = std::max(fade, 0.0f);
    camera_cross_.reset();
    if (!from_player && fade > 0) {
        if (const auto was = camera_target_point(camera_[1].track, camera_[1].head)) {
            camera_cross_ = CameraCross{camera_[1].track, camera_[1].head, *was, time_, fade};
        }
    }
    camera_restore_.reset();
    camera_[1] = {npc, time_, from_player ? fade : 0.0f, head};
    touch();
}

void World::play_camera(EntityId track, bool as_target) {
    auto* key = dynamic_cast<CameraKey*>(entity(track));
    if (!key || key->removed()) {
        return;
    }
    // From the player's view it comes over its FromPlayerTime (0x1017d280);
    // from another track it cuts (the original fades between the two).
    const bool from_player = camera_[0].track == kNoEntity && camera_[1].track == kNoEntity;
    camera_restore_.reset();
    if (as_target) {
        camera_cross_.reset();
    }
    camera_[as_target ? 1 : 0] = {track, time_, from_player ? std::max(key->number("FromPlayerTime"), 0.0f) : 0.0f};
    key->play(*this, as_target);
    touch();
}

void World::restore_camera(float seconds) {
    for (const CameraRole& role : camera_) {
        if (const Entity* track = entity(role.track)) {
            seconds = std::max(seconds, track->number("ToPlayerTime"));
        }
    }
    if (seconds <= 0) {
        camera_ = {};
        camera_restore_.reset();
        camera_cross_.reset();
    } else if (camera_[0].track != kNoEntity || camera_[1].track != kNoEntity) {
        camera_restore_ = CameraRestore{time_, seconds, camera_weight()};
    }
    touch();
}

void World::free_player() {
    if (!player_) {
        return;
    }
    // Using again what is in use stops it (World::use).
    for (const EntityId id : {planting_, lockpicking_, dancing_}) {
        if (Entity* e = entity(id)) {
            e->use(*this, player_->id());
        }
    }
    planting_ = lockpicking_ = dancing_ = kNoEntity;
    frenzy_.end(*this);
    frenzy_.grapple_over();
    drop_shot();
    restore_camera(0);
    camera_ = {}; // (Now, whatever time the tracks would take.)
    camera_restore_.reset();
    camera_cross_.reset();
    remove_player_controller();
    player_->free(*this);
    touch();
}

void World::kill_cameras() {
    // 0x10071970: each camera_cinematic, EndShot for the player first if it
    // runs its shot (0x1006e890, then 0x10070990), is removed (0x101cd940);
    // then each camera_track.
    for (const EntityId id : find_by_class("camera_cinematic")) {
        if (cinematic_shot_ && cinematic_shot_->camera == id) {
            end_shot(id);
        }
        remove(id);
    }
    for (const EntityId id : find_by_class("camera_track")) {
        remove(id);
    }
}

void World::start_shot(EntityId camera) {
    // InputStartShot (0x10070720) for the player (UTIL_PlayerByIndex(1)):
    // 0x10070780 finds the four entities by name (FindEntityByName,
    // 0x100f7770: the first of the name), sets the shot on the player's
    // camera if they have one (a conversation's) or makes a new one
    // (0x10070470), copies m_bDrawPlayer onto it (+0x640, which spawnflag 2
    // sets at spawn, 0x1006d9a0), gives it the player's view (0x1017cef0)
    // and holds the player (0x1015ef40, m_bIsImmobilized).
    const Entity* cam = entity(camera);
    if (!cam || cam->removed() || !player_) {
        return;
    }
    CinematicShot shot;
    shot.camera = camera;
    shot.shot = std::string(cam->value("shotname"));
    static constexpr const char* kKeys[] = {"startent", "endent", "target1", "target2"};
    for (std::size_t i = 0; i < shot.named.size(); ++i) {
        const std::string_view name = cam->value(kKeys[i]);
        if (name.empty()) {
            continue;
        }
        const auto found = name.front() == '!' ? resolve(name, kNoEntity, camera) : find_by_name(name);
        for (const EntityId id : found) {
            if (const Entity* e = entity(id); e && !e->removed()) {
                shot.named[i] = id;
                break;
            }
        }
    }
    shot.draw_player = (static_cast<int>(cam->number("spawnflags")) & 2) != 0;
    shot.was_immobile = cinematic_shot_ ? cinematic_shot_->was_immobile : player_->immobile;
    player_->immobile = true;
    cinematic_shot_ = std::move(shot);
    ++shot_serial_;
    touch();
}

void World::end_shot(EntityId camera) {
    // InputEndShot (0x10070750) for the player: 0x10070990 takes the
    // player's camera away (0x1017cef0 with none; a camera it made itself,
    // spawnflag 4, is removed with it), lets the player go (0x1015ef60) and
    // clears two of the player's m_iVFlags (1 and 8, +0x1d60; what they
    // mark was not read). Then the camera_cinematic removes itself if it has
    // spawnflag 4 (0x101cd940).
    drop_shot();
    if (const Entity* cam = entity(camera);
        cam && !cam->removed() && (static_cast<int>(cam->number("spawnflags")) & 4) != 0) {
        remove(camera);
    }
}

void World::drop_shot() {
    if (player_) {
        player_->immobile = false;
    }
    cinematic_shot_.reset();
    ++shot_serial_;
    touch();
}

void World::cancel_shot() {
    if (!cinematic_shot_) {
        return;
    }
    if (player_) {
        player_->immobile = cinematic_shot_->was_immobile;
    }
    cinematic_shot_.reset();
    ++shot_serial_;
    touch();
}

template <typename Motion>
std::optional<Transform> World::compose(EntityId id, const Motion& motion_of) const {
    std::optional<Transform> out;
    // Walk up the parents (bounded, in case a map names a cycle).
    for (int depth = 0; depth < 16 && id != kNoEntity; ++depth) {
        const Entity* e = entity(id);
        if (!e) {
            break;
        }
        if (depth > 0 && player_ && id == player_->id()) {
            const Transform ridden = player_pose();
            return out ? ridden.after(*out) : ridden;
        }
        if (const auto& m = motion_of(*e); m) { // (By reference where it can: asked for each thing a trace looks at.)
            out = out ? m->after(*out) : *m;
        }
        if (e->tied_) {
            out = out ? e->tied_->after(*out) : *e->tied_;
        }
        id = e->parent();
    }
    return out;
}

std::optional<Transform> World::carried_transform(EntityId id) const {
    return compose(id, [](const Entity& e) -> const std::optional<Transform>& { return e.motion(); });
}

Transform World::player_pose() const {
    return player_ ? angle_pose(player_->feet(), {0.0f, player_->facing(), 0.0f}) : Transform{};
}

bool World::rides_player(EntityId id) const {
    return player_ && id != player_->id() && family(id) == player_->id();
}

std::optional<Transform> World::carrying_transform(EntityId parent) const {
    return player_ && parent == player_->id() ? player_pose() : carried_transform(parent);
}

std::optional<Transform> World::carrier(const Entity& e) const {
    std::optional<Transform> out = e.parent() != kNoEntity ? carrying_transform(e.parent()) : std::nullopt;
    if (e.tied_) {
        out = out ? out->after(*e.tied_) : *e.tied_;
    }
    return out;
}

std::optional<Transform> World::render_transform(EntityId id) const {
    const std::optional<Transform> out = carried_transform(id);
    const Entity* e = entity(id);
    if (!e || !e->rest()) {
        return out;
    }
    return out ? out->after(*e->rest()) : *e->rest();
}

void World::lay_brush(Entity& e) {
    e.rest_.reset();
    if (!e.value("model").starts_with("*")) {
        return;
    }
    if (const auto turn = formats::brush_turn(e.classname(), e.value("angles"))) {
        // About its origin: p' = R (p - origin) + origin.
        const formats::Vec3 o = e.origin();
        Transform t;
        t.rotation = *turn;
        const formats::Vec3 moved = t.apply(o);
        t.translation = {o[0] - moved[0], o[1] - moved[1], o[2] - moved[2]};
        e.rest_ = t;
    }
}

void World::tie_open(EntityId door) {
    const Entity* d = entity(door);
    if (!d || !d->motion() || d->parent() != kNoEntity) {
        return; // One with a parent spawns after everything is tied (0x10136771).
    }
    // The leaf's box shut and as it stands, to tell which of the two a child
    // was put on.
    const std::string_view model = d->value("model");
    const auto index = model.starts_with("*")
                           ? static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10))
                           : std::size_t{0};
    const bool box = index > 0 && index < bsp_.models.size();
    const Transform shut = d->rest().value_or(Transform{}).after(Transform::translate(d->origin()));
    const auto off = [&](const Transform& leaf, const formats::Vec3& at) {
        const formats::BspModel& m = bsp_.models[index];
        const formats::Vec3 p = inverse(leaf).apply(at);
        float sum = 0;
        for (int k = 0; k < 3; ++k) {
            const float out = std::max({m.mins[k] - p[k], p[k] - m.maxs[k], 0.0f});
            sum += out * out;
        }
        return sum;
    };
    for (const auto& e : entities_) {
        if (e->parent() != door || e->removed()) {
            continue;
        }
        if (box && off(shut, e->origin()) < off(d->motion()->after(shut), e->origin())) {
            continue; // OpenBL's: put on the leaf where it is shut, it goes with it.
        }
        e->tied_ = inverse(*d->motion());
    }
}

std::optional<Transform> World::drawn_transform(EntityId id) const {
    if (!physics_.drawn_between()) {
        return render_transform(id); // (No body moved in the last tick.)
    }
    const std::optional<Transform> out =
        compose(id, [&](const Entity& e) { return physics_.drawn_motion(*this, e.id()); });
    const Entity* e = entity(id);
    if (!e || !e->rest()) {
        return out;
    }
    return out ? out->after(*e->rest()) : *e->rest();
}

Player& World::spawn_player() {
    if (player_) {
        return *player_;
    }
    formats::Vec3 feet{};
    for (const auto& e : entities_) {
        if (e->classname() == "info_player_start") {
            feet = e->origin();
            break;
        }
    }
    const bool kept = restore_slot_ != kNoEntity && static_cast<std::size_t>(restore_slot_) < entities_.size();
    const auto id = kept ? restore_slot_ : static_cast<EntityId>(entities_.size());
    restore_slot_ = kNoEntity;
    auto player = std::make_unique<Player>(id, feet);
    player_ = player.get();
    player_->spawned_ = true;
    player_->created_ = true;
    if (player_character_) {
        player_->set_character(std::move(*player_character_));
        player_character_.reset();
    } else if (rules_) {
        player_->set_character(Character(*rules_));
    }
    if (kept) {
        entities_[id] = std::move(player);
        class_lists_.clear();
    } else {
        entities_.push_back(std::move(player));
    }
    stats_.entities = entities_.size();
    player_->teleport(*this, {feet[0], feet[1], feet[2] + 1.0f});
    touch();
    return *player_;
}

Character* World::character(EntityId id) {
    if (const auto it = npc_characters_.find(id); it != npc_characters_.end()) {
        return &it->second;
    }
    const Entity* e = entity(id);
    if (!rules_ || !e || !npc_character_class(e->classname())) {
        return nullptr;
    }
    const auto known = [&](std::string_view name) {
        return std::any_of(rules_->templates.begin(), rules_->templates.end(),
                           [&](const formats::CharTemplate& t) { return formats::iequals(t.template_name, name); });
    };
    std::string name(e->value("stattemplate"));
    if (name.empty() || !known(name)) {
        name = "NPCGeneric";
    }
    if (!known(name)) {
        return nullptr;
    }
    Character c = Character::from_template(*rules_, name, 1);
    c.npc = true;
    take_group_rules(id, c);
    return &npc_characters_.emplace(id, std::move(c)).first->second;
}

namespace {

// The template an NPC's character is made from, as World::character has it.
std::string template_of(const Entity& e, const Rules& rules) {
    const std::string_view name = e.value("stattemplate");
    const bool known = std::any_of(rules.templates.begin(), rules.templates.end(),
                                   [&](const formats::CharTemplate& t) { return formats::iequals(t.template_name, name); });
    return !name.empty() && known ? std::string(name) : "NPCGeneric";
}

} // namespace

void World::take_group_rules(EntityId id, Character& c) {
    const Entity* e = entity(id);
    if (!e || !rules_ || ((!group_rules_ || group_rules_->empty()) && c.by_rules.empty())) {
        return;
    }
    const std::string name = template_of(*e, *rules_);
    const Character plain = Character::from_template(*rules_, name, 1);
    auto now = group_rules_ ? group_rules_->stats(*rules_, {name, e->classname(), e->targetname(), group_map_, id}, plain)
                            : std::map<std::string, int, ILess>();
    // Each stat a rule gives or gave: from what it was given to what it is
    // given now, unless something has changed it since.
    const auto change = [&](const std::string& stat, int to) {
        const auto had = c.by_rules.find(stat);
        const int from = had != c.by_rules.end() ? had->second : plain.current(stat);
        if (to != from && c.current(stat) == from) {
            c.set(stat, to);
        }
    };
    for (const auto& [stat, value] : c.by_rules) {
        if (!now.contains(stat)) {
            change(stat, plain.current(stat));
        }
    }
    for (const auto& [stat, value] : now) {
        change(stat, value);
    }
    c.by_rules = std::move(now);
}

void World::take_group_rules() {
    for (auto& [id, c] : npc_characters_) {
        if (!dead(c)) {
            take_group_rules(id, c);
        }
    }
}

void World::set_group_rules(const GroupRules* rules, std::string map) {
    group_rules_ = rules;
    group_map_ = std::move(map);
    for (const auto& e : entities_) {
        give_weapons(*e);
    }
}

void World::give_weapons(Entity& e) {
    const auto arms = [](const GroupRule& r) { return !r.weapon.empty() || !r.second_weapon.empty(); };
    if (!group_rules_ || !rules_ || !npc_character_class(e.classname()) ||
        std::none_of(group_rules_->rules().begin(), group_rules_->rules().end(), arms)) {
        return;
    }
    const std::string name = template_of(e, *rules_);
    if (name == "NPCGeneric" && std::none_of(rules_->templates.begin(), rules_->templates.end(), [&](const auto& t) {
            return formats::iequals(t.template_name, name);
        })) {
        return;
    }
    const auto given = group_rules_->weapons(*rules_, {name, e.classname(), e.targetname(), group_map_, e.id()},
                                             Character::from_template(*rules_, name, 1));
    if (!given.first.empty()) {
        e.set_value("additionalequipment", given.first);
    }
    if (!given.second.empty()) {
        e.set_value("alternateequipment", given.second);
    }
}

void World::note_struck(EntityId victim) {
    Entity* e = entity(victim);
    const Character* c = e ? e->character() : nullptr;
    if (!c) {
        c = character(victim);
    }
    if (!c || dead(*c)) {
        return;
    }
    if (impact_fortitude_soak(*c)) {
        struck_[victim] = {time_, StruckFlash::Fortitude};
        // One of the discipline's three, evenly; one left empty is the first.
        static constexpr std::string_view kKeys[] = {"Snd_Extra1UI", "Snd_Extra2UI", "Snd_Extra3UI"};
        if (const formats::StatDef* fortitude = rules_ ? rules_->stat("Fortitude") : nullptr) {
            std::string_view sound =
                formats::vdata_field(fortitude->fields, kKeys[std::uniform_int_distribution<int>(0, 2)(sound_rng_)]);
            if (sound.empty()) {
                sound = formats::vdata_field(fortitude->fields, kKeys[0]);
            }
            if (!sound.empty()) {
                play_sound(victim, std::string(sound), 1.0f, 75);
            }
        }
    } else if (impact_blood_shield(*c)) {
        struck_[victim] = {time_, StruckFlash::BloodShield};
    }
}

World::StruckFlash World::struck_flash(EntityId id) const {
    const auto it = struck_.find(id);
    if (it == struck_.end() || time_ - it->second.first > kStruckFlash) {
        return StruckFlash::None;
    }
    const Entity* e = entity(id);
    const Character* c = e ? e->character() : nullptr;
    if (!c) {
        if (const auto npc = npc_characters_.find(id); npc != npc_characters_.end()) {
            c = &npc->second;
        }
    }
    if (!c || dead(*c)) {
        return StruckFlash::None;
    }
    // What gave it, gone meanwhile, takes it along (Fx_Fortitude coming off
    // clears the render fx, 0x101f92fe; Fx_Bloodshield's, 0x101f931d).
    const bool still = it->second.second == StruckFlash::Fortitude ? impact_fortitude_soak(*c) : impact_blood_shield(*c);
    return still ? it->second.second : StruckFlash::None;
}

void World::flinch(EntityId id, const formats::Vec3& along, int bits, float points) {
    Entity* e = entity(id);
    const Character* c = e ? e->character() : nullptr;
    if (!c) {
        c = character(id);
    }
    if (!e || !c || dead(*c) || ming_xiao_class(e->classname())) {
        return;
    }
    if (const auto* npc = dynamic_cast<const Npc*>(e);
        npc && npc->stone() &&
        (npc->stone()->dying || (bits & (damage_bits::Bullet | damage_bits::Buckshot)) != 0 || points < 1.0f)) {
        return;
    }
    const float facing = player_ && player_->id() == id ? player_->facing() : e->yaw();
    // (The original works the angle out only for one with an x or a y above
    // 0, meant as "not 0": a quarter of the ways round count as from behind.)
    const float way = std::hypot(along[0], along[1]) > 1e-4f
                          ? std::atan2(along[1], along[0]) * 57.29577951308232f - facing
                          : 0.0f;
    Flinch f;
    f.head = std::uniform_int_distribution<int>(0, 1)(sound_rng_) == 0;
    f.yaw = std::remainder(way + std::uniform_real_distribution<float>(-30.0f, 30.0f)(sound_rng_), 360.0f);
    f.start = time_;
    f.serial = ++flinch_serial_;
    auto& kept = flinches_[id];
    *std::min_element(kept.begin(), kept.end(),
                      [](const Flinch& a, const Flinch& b) { return a.start < b.start; }) = f;
}

std::vector<World::Flinch> World::flinches(EntityId id) const {
    std::vector<Flinch> out;
    if (const auto it = flinches_.find(id); it != flinches_.end()) {
        for (const Flinch& f : it->second) {
            if (f.serial != 0 && f.start <= time_ && time_ - f.start < kFlinchSeconds) {
                out.push_back(f);
            }
        }
    }
    return out;
}

int World::special_damage(EntityId victim, EntityId attacker) {
    Entity* e = entity(victim);
    Character* c = e ? e->character() : nullptr;
    if (!c) {
        c = character(victim);
    }
    const Entity* by = entity(attacker);
    if (!c) {
        return 0;
    }
    const int percent = by ? sim::special_damage(*c, by->classname()) : 0;
    if (percent <= 0) {
        c->misc_flags &= ~Character::kSpecialHit;
        return 0;
    }
    c->misc_flags |= Character::kSpecialHit;
    // Each that names the attacker is heard.
    for (const auto& [name, count] : c->items) {
        const auto def = c->rules().item_defs.find(name);
        if (count > 0 && def != c->rules().item_defs.end() && !def->second.special_damage.sound.empty() &&
            def->second.special_damage.percent > 0 &&
            iequals(def->second.special_damage.critter, by->classname())) {
            play_sound(victim, def->second.special_damage.sound, 1.0f, 75);
        }
    }
    return percent;
}

std::vector<EntityId> World::struck_flashing() const {
    std::vector<EntityId> out;
    for (const auto& [id, when] : struck_) {
        if (struck_flash(id) != StruckFlash::None) {
            out.push_back(id);
        }
    }
    return out;
}

bool World::hurt_npc(EntityId id, float points, int bits, EntityId attacker, const HurtFrom& from) {
    Character* c = character(id);
    Entity* e = entity(id);
    if (!c || !e || dead(*c)) {
        return false;
    }
    // An invincible NPC (m_bInvincible: the "invincible" key, its
    // MakeInvincible input) refuses all damage: every NPC class's
    // OnTakeDamage is the troika's (0x102bed30) or calls it (the werewolf's,
    // the zombie's), which returns 0 before the base's: no points, pain,
    // memory of who struck or condition, so it does nothing about it either
    // (docs/scripting/damage.md#invincible). First it fires its OnDamaged,
    // itself the activator, once a moment (+0x5d98, the time it last did):
    // what the tutorial's Jack answers a blow by. The taxi driver's own
    // (0x103b3910) returns 0 and fires nothing.
    if (iequals(e->classname(), "npc_VTaxiDriver")) {
        return false;
    }
    if (e->number("invincible") != 0) {
        double& last = refused_at_.try_emplace(id, -1.0).first->second;
        if (last != time_) {
            last = time_;
            e->fire_output(*this, "OnDamaged", id);
        }
        return false;
    }
    // One with a stake through its heart (OpenBL's;
    // docs/scripting/melee.md#staking): the player's melee blow is its death,
    // soaked or not; whatever else strikes it brings it to.
    bool finished = false;
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->staked()) {
        finished = from.melee && player_ && attacker == player_->id();
        if (finished) {
            points = std::max(points, static_cast<float>(hit_points(*c)) + 1.0f);
        } else {
            npc->set_staked(false);
        }
    }
    // Catching fire (CBaseCombatCharacter::CreateDamageEffects, 0x10330d00,
    // from the base's OnTakeDamage at 0x103304ff): a burn (DMG_BURN) on one
    // that can be set on fire lights it for 4 to 5.5 s (BurnHitbox,
    // 0x1032f770, RandomFloat(4, 5.5)), keeps a copy of the damage
    // (+0x65a8) and forces its SCHED_TROIKA_ONFIRE (0x10331042); the flag it
    // returns makes OnTakeDamage stop there (0x1033050b): no points, floater,
    // pain or OnDamaged until the burning loop's end deals the copy
    // (end_burning). *Not read:* the original lights only a burn that names
    // a hitbox (its +0x14 above 0); OpenBL lights every burn.
    if ((bits & 8) != 0 && !finished && can_be_set_on_fire(id)) {
        NpcFire& fire = npc_fires_[id];
        const float seconds = std::uniform_real_distribution<float>(4.0f, 5.5f)(fire_rng_);
        fire.lit = true;
        fire.out_at = time_ + seconds;
        fire.held.push_back({points, bits, attacker, from});
        ignitions_.push_back({id, seconds});
        return false;
    }
    // A blast throws them, whatever they soak of it: from where it went off.
    if (const float thrown_by = from.blast_dice > 0 ? from.blast_dice : points;
        (bits & damage_bits::Blast) && thrown_by > 0) {
        const bool by = !from.at && attacker != kNoEntity && entity(attacker);
        note_blast_throw({id, by ? std::optional(world_center(attacker)) : from.at, thrown_by});
    }
    if (!finished && !from.certain) {
        points = change_damage(id, attacker, points, bits);
    }
    // hw_609_1's Andrei (CNPC_VAndreiBlood::OnTakeDamage_Alive, 0x1035e6d0):
    // out of reach while untouchable; before his fight every blow zeroed;
    // in it each counts, and the one that would bring his Health to
    // Max_Health is zeroed and marks him dying (game::AndreiBlood then
    // runs his death). *OpenBL's:* that is tested with the points the blow
    // deals; the original tests its raw damage (the dice or the rolled
    // points before soak).
    if (auto* npc = dynamic_cast<Npc*>(e); npc && andrei_blood_class(e->classname())) {
        Npc::BloodBoss& boss = npc->blood_boss();
        if (boss.untouchable) {
            return false;
        }
        if (boss.activated) {
            ++boss.hits;
            if (static_cast<float>(c->health()) + points >= static_cast<float>(c->max_health())) {
                boss.dying = true;
                points = 0;
            }
        } else {
            points = 0;
        }
    }
    // Bach (CNPC_VBach::OnTakeDamage, 0x10363c70): nothing before his fight;
    // his shield stops shots (docs/scripting/bach.md#his-shield).
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->bach()) {
        points = npc->bach()->take_damage(points, bits);
        if (points < 0) {
            return false;
        }
    }
    // The Sheriff (CNPC_VSheriffMan::OnTakeDamage_Alive, 0x103b0ea0): the
    // blow his health would not outlast is taken as none and marks him dead,
    // and he takes no more (m_takedamage 0); game::Sheriff then triggers the
    // map's relay (docs/scripting/sheriff.md). *OpenBL's:* tested with the
    // points the blow deals, as hw_609_1's Andrei above.
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->sheriff()) {
        SheriffState& s = *npc->sheriff();
        if (s.dead) {
            return false;
        }
        if (static_cast<float>(c->health()) + points >= static_cast<float>(c->max_health())) {
            s.dead = true;
            touch();
            return false;
        }
    }
    // The bat (CNPC_VManBat::OnTakeDamage_Alive, 0x1038e880): under 25
    // health only the player's blow counts.
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->manbat()) {
        if (hit_points(*c) < 25 && !(player_ && attacker == player_->id())) {
            return false;
        }
    }
    // A ghoul croucher (CNPC_VGhoulCroucher::OnTakeDamage_Alive, 0x1037bc90):
    // disturbed by whoever struck it, and out of its pose at once, with no
    // get-out (docs/scripting/ghoul_crouchers.md#waking).
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->ghoul_croucher()) {
        npc->disturb(*this, attacker);
        npc->croucher_exited(*this);
    }
    // Ming Xiao (CNPC_VMingXiao::OnTakeDamage_Alive, 0x10395ae0): her
    // tentacles take what strikes them, her body a share
    // (docs/scripting/ming_xiao.md#her-damage).
    std::optional<int> own_floater;
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->ming_xiao()) {
        const MingXiaoHurt hurt = ming_xiao_take_damage(*this, *npc, points, from);
        points = hurt.health;
        own_floater = hurt.floater;
    }
    // A severed tentacle of hers (CNPC_VMingXiaoTentacle::OnTakeDamage_Alive,
    // 0x1039e890): its killing blow begins its death, which
    // game::MingXiaoTentacle plays out (docs/scripting/ming_xiao.md#its-death).
    bool dying = false;
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->ming_xiao_tentacle()) {
        dying = ming_xiao_tentacle_take_damage(*this, *npc, points, attacker).dying;
    }
    // She or a proxy of hers (CNPC_VMingXiao::Event_Killed, 0x10395ba0):
    // the killing blow begins the death, which game::MingXiao plays out
    // (docs/scripting/ming_xiao.md#her-death, #a-proxys-death).
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->ming_xiao()) {
        dying = ming_xiao_take_killing_blow(*this, *npc, points, attacker);
    }
    // The Gargoyle (CNPC_VGargoyle::OnTakeDamage_Alive, 0x10378c10): any
    // damage, whoever's, makes him hate the player (AddClassRelationship
    // CLASS_PLAYER D_HT 10); and Event_Killed only begins his death
    // (docs/scripting/gargoyle.md#his-death). *OpenBL's:* nothing more
    // counts while he dies.
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->stone()) {
        if (!e->hates_player()) {
            e->set_value("player_reaction", "D_HT 10");
            touch();
        }
        if (points > 0 && static_cast<int>(points) >= hit_points(*c)) {
            npc->stone()->dying = dying = true;
            e->set_value("invincible", "1");
            touch();
        }
    }
    note_struck(id);
    // Its points float over it (the base's, 0x1033058b), unless a boss's
    // code floated its own in their place; a blow soaked to nothing floats
    // nothing (docs/UI.md#damage-floaters).
    if (own_floater) {
        if (*own_floater > 0) {
            note_floater({id, *own_floater});
        }
    } else if (points > 0) {
        note_floater({id, static_cast<int>(points)});
    }
    if (points > 0) {
        note_damage({id, points, bits, attacker});
        make_noise(NoiseType::NpcTakeDamage, e->position(), id); // (Where it is, not its place in the map.)
        if (player_ && attacker == player_->id()) {
            perception_.struck_by_player(*this, id);
        }
    }
    if (Npc* npc = dynamic_cast<Npc*>(e)) {
        npc->note_hit(attacker);
        // CNPC_VZombie::OnTakeDamage (0x103e06d0): a hit more than
        // zombie_gib_amt (100) over the hit points it has left marks it to
        // be blown apart when it dies, for good.
        if (zombie_class(e->classname()) && points > static_cast<float>(kZombieGibAmount + hit_points(*c))) {
            e->set_value("zombie_gib", "1");
        }
    }
    // Dying, it keeps a hit point until its death schedule ends (OpenBL's:
    // the original's is at 0 or less, its life state dying).
    const float taken = dying ? std::min(points, static_cast<float>(hit_points(*c) - 1)) : points;
    const bool hurt = take_damage(*c, taken, bits) > 0 || dying;
    if (hurt) {
        // Its own activator (0x10265f1c), whoever struck it.
        e->fire_output(*this, "OnDamaged", id);
        // CAI_BaseNPC::OnTakeDamage_Alive (0x10265f2b): at half its health
        // or under, at every hurt, the killing one too; its own activator.
        if (hit_points(*c) <= c->max_health() / 2) {
            e->fire_output(*this, "OnHalfHealth", id);
        }
    }
    if (dying) {
        return false;
    }
    if (!dead(*c)) {
        if (hurt) {
            play_character_sound(*this, id, "pain");
        }
        // At an instant-death place (CAI_BaseNPCTroika::
        // OnTakeDamage_Alive, 0x102beda0): a blow of any damage, soaked or
        // not, that leaves it alive is its death there all the same
        // (game::NpcPlaces plays it). A killing blow kills it as anywhere.
        if (auto* npc = dynamic_cast<Npc*>(e); npc && points > 0) {
            if (npc->one_hit_kill() || finished) {
                // ONE_HIT_KILL (0x102bee93): Event_Killed at once (one
                // knocked out, docs/scripting/reactions.md#the-knockout).
                take_damage(*c, static_cast<float>(hit_points(*c)) + 1.0f, 0);
                die(id, *e, *c, attacker);
                return true;
            }
            npc->strike_place_death(attacker);
        }
        return false;
    }
    die(id, *e, *c, attacker, gibs_on_death(e->classname(), bits));
    return true;
}

bool catches_fire_class(std::string_view classname) {
    static constexpr std::string_view kClasses[] = {
        "npc_VHuman",        "npc_VHumanCombatant", "npc_VPedestrian",  "npc_VDialogPedestrian", "npc_VCop",
        "npc_VGuard1",       "npc_VTaxiDriver",     "npc_VHunter",      "npc_VYukie",            "npc_VHumanCombatPatrol",
        "npc_VSabbatGunman", "npc_VStalker",        "npc_VProneDialog", "npc_VVampire",          "npc_VBrujah",
        "npc_VGangrel",      "npc_VLasombra",       "npc_VMalkavian",   "npc_VNosferatu",        "npc_VToreador",
        "npc_VTremere",      "npc_VVentrue"};
    return std::any_of(std::begin(kClasses), std::end(kClasses),
                       [&](std::string_view c) { return iequals(c, classname); });
}

bool World::npc_on_fire(EntityId id) const {
    const auto it = npc_fires_.find(id);
    return it != npc_fires_.end() && it->second.lit && time_ < it->second.out_at;
}

bool World::can_be_set_on_fire(EntityId id) const {
    const Entity* e = entity(id);
    const Character* c = e ? const_cast<World*>(this)->character(id) : nullptr;
    if (!e || !c || dead(*c) || e->removed() || !catches_fire_class(e->classname())) {
        return false;
    }
    if (const auto it = npc_fires_.find(id); it != npc_fires_.end() && it->second.dealing) {
        return false;
    }
    const auto cool = fire_cooldowns_.find(id);
    return !npc_on_fire(id) && (cool == fire_cooldowns_.end() || time_ > cool->second);
}

bool World::can_be_staked(EntityId id) const {
    const Entity* e = entity(id);
    const auto* npc = dynamic_cast<const Npc*>(e);
    const Character* c = npc ? const_cast<World*>(this)->character(id) : nullptr;
    if (!c || dead(*c) || e->removed() || e->hidden() || !npc_character_class(e->classname())) {
        return false;
    }
    // A vampire, and not one the story needs: no boss, nobody with a
    // conversation, nobody who takes no damage; nor one on fire, whose
    // schedule nothing interrupts. (Its template has to say "Kindred": a
    // character without one, an animal, passes for one on its sheet.)
    const std::string kindred(formats::vdata_field(template_of(*this, id).general, "Kindred"));
    if (std::atoi(kindred.c_str()) == 0 || c->boss || e->number("is_bossmonster") != 0 ||
        !e->value("dialogname").empty() || e->number("invincible") != 0 || npc->staked() || npc_on_fire(id)) {
        return false;
    }
    return static_cast<float>(hit_points(*c)) < kStakeBelow * static_cast<float>(c->max_health());
}

void World::deal_held_burns(EntityId id) {
    const auto it = npc_fires_.find(id);
    if (it == npc_fires_.end()) {
        return;
    }
    // Each copy as TakeDamage deals it (0x100a1250, oldest first). They are
    // burns, but the NPC is still on fire as they land (COND_ON_FIRE is
    // cleared after them), so they light nothing. *OpenBL's:* a fire run out
    // before the loop's end would let the original's copies light it again.
    it->second.dealing = true;
    const std::vector<NpcFire::Held> held = std::exchange(it->second.held, {});
    for (const NpcFire::Held& h : held) {
        hurt_npc(id, h.points, h.bits, h.attacker, h.from);
    }
    if (const auto again = npc_fires_.find(id); again != npc_fires_.end()) {
        again->second.dealing = false;
    }
}

void World::end_burning(EntityId id) {
    deal_held_burns(id);
    const Character* c = character(id);
    if (!c || dead(*c)) {
        return; // Its fires burn on, on the body, to their end.
    }
    // Alive: each hitbox's fire turned off (vtable +0x3c8) and removed 2 s
    // on (0x100fbbb0); COND_ON_FIRE cleared and none catches for 15 s
    // (0x102ad110, 0x10463584).
    if (const auto it = npc_fires_.find(id); it != npc_fires_.end()) {
        if (it->second.lit && time_ < it->second.out_at) {
            fires_out_.push_back(id);
        }
        npc_fires_.erase(it);
    }
    fire_cooldowns_[id] = time_ + 15.0;
}

bool World::kill_npc(EntityId id, EntityId attacker, bool gibbed) {
    Character* c = character(id);
    Entity* e = entity(id);
    if (!c || !e || dead(*c)) {
        return false;
    }
    if (auto* npc = dynamic_cast<Npc*>(e); npc && npc->stone() && !gibbed) {
        npc->stone()->dying = true;
        e->set_value("invincible", "1");
        touch();
        return false;
    }
    // Dead on its sheet: its hit points taken as plain damage, no more.
    take_damage(*c, static_cast<float>(hit_points(*c)) + 1.0f, 0);
    die(id, *e, *c, attacker, gibbed);
    return true;
}

void World::mark_dead(EntityId id) {
    const Entity* e = entity(id);
    if (!scripts_ || !e) {
        return;
    }
    const std::string_view name = e->targetname();
    if (!name.empty() && name.find_first_of("\"\\\n\r") == std::string_view::npos) {
        scripts_->run("MarkAsDead(\"" + std::string(name) + "\")", {kNoEntity, kNoEntity});
    }
}

void World::mark_all_dead() {
    for (const auto& [id, c] : npc_characters_) {
        if (const Entity* e = entity(id); e && dead(c)) {
            mark_dead(id);
        }
    }
}

void World::die(EntityId id, Entity& entity, const Character& character, EntityId attacker, bool gibbed) {
    Entity* e = &entity;
    deaths_.push_back(id);
    tell({Happening::Kind::Died, id, attacker, 0, 0, {}});
    play_character_sound(*this, id, "death");
    e->fire_output(*this, "OnDeath", attacker);
    mark_dead(id);
    maker_child_died(*this, id);
    // The body: a static criminal act of 3 for good (0x102bf340; reactions.md),
    // where it lies. Until 2027-01-02 it was where the map had put them.
    const formats::Vec3 body = e->position();
    // (The player's doing unless another NPC killed it, one that is not with
    // the player: a follower, or one possessed. What else kills, a prop, a
    // fire, a fall, may well come of them.)
    const auto* killer = attacker == id ? nullptr : dynamic_cast<const Npc*>(this->entity(attacker));
    const bool players = !killer || attacker == controller_ || (player_ && killer->follower_boss(*this) == player_->id());
    reactions_.add_static_act({false, {body[0], body[1], body[2] + 16.0f}, 3, 1e30, kNoEntity, id, 0, players});
    if (player_ && attacker == player_->id()) {
        // The player's kill (CNPC_VPlayerController::Event_TookLife): a
        // criminal act of 4, and an innocent's costs Humanity
        // (docs/scripting/reactions.md#humanity).
        // The Odious Chalice counts it first (0x1017fb48).
        if (Character* pc = player_->character()) {
            chalice_kill(*pc);
        }
        criminal_act(4, -1, "Event_TookLife");
        if (innocent(*this, id)) {
            humanity_toward(*this, 3);
        }
    }
    drop_weapon(id);
    if (gibbed) {
        // Event_Gibbed (CAI_BaseNPC, 0x102658f0): CorpseGib; no corpse is
        // made, so none burns (CreateCorpse is Event_Dying's) and none
        // keeps loot. Its gibs are explosive (HasExplosiveGibs, 0x10348a60:
        // every class), so it is not removed:
        gib_corpse(*this, id, false);
        // CreateSecondaryDiscParticles (0x100544f0) by its +0xfd0, which is
        // 2 (0x103272a6) but for npc_VGargoyle's 3 (0x10377aa9: none): misc
        // flag Allow_Thaum_Exp, and the table's third entry (0x1053e4c8 +
        // 72), a disc_particle of D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter
        // at Bip01 Spine2 (attach type 2), for 5 s (0x10054613).
        if (!gargoyle_class(e->classname())) {
            if (Character* mutable_character = this->character(id)) {
                mutable_character->misc_flags |= 1u << 3; // Allow_Thaum_Exp.
            }
            bone_particles_.push_back({id, "D_Thaum_Bld_Cauldron_Explode_Tgt_Emitter", "Bip01 Spine2", 5.0f});
        }
        // Then its ScriptHide (vtable 0x134, 0x102c1ce0 for an NPC): only
        // the pieces are seen. And CorpseFade, which removes it in the end.
        if (Npc* npc = dynamic_cast<Npc*>(e)) {
            npc->show(*this, false);
            npc->corpse_fade(*this);
        } else {
            remove(id);
        }
        return;
    }
    burn_body(id, character);
}

void World::burn_model(EntityId id) {
    if (!burnt_.insert(id).second) {
        return;
    }
    burnings_.push_back({id,
                         npc_female(*this, id) ? "models/character/npc/common/skeleton/skeleton_female.mdl"
                                               : "models/character/npc/common/skeleton/skeleton_male.mdl",
                         true});
}

bool World::burn_body(EntityId id, const Character& character) {
    if (!character.burning_death) {
        return false;
    }
    // CreateCorpse (0x1032c3cf): EmitSound at volume 1, attenuation 0.8
    // (sound level 50 + 20 / 0.8 = 75), pitch 100.
    play_sound(id, "character/vampire burning death.wav", 1.0f, 75);
    const bool mine = player_ && id == player_->id();
    const bool female = mine ? !character.male() : npc_female(*this, id);
    // Burnt away alive already (burn_model): nothing more to draw.
    if (burnt_.count(id) == 0) {
        burnings_.push_back({id, female ? "models/character/npc/common/skeleton/skeleton_female.mdl"
                                        : "models/character/npc/common/skeleton/skeleton_male.mdl"});
    }
    if (!mine) {
        // The corpse's think: SUB_Remove at curtime + 10 (0x1032c33e). A
        // think, not an input: a hidden body goes too (the tutorial's Sabbat).
        queue_direct_input("!self", "Kill", "", 10.0, kNoEntity, id);
    }
    return true;
}

EntityId World::drop_weapon(EntityId id) {
    const Entity* e = entity(id);
    if (!e || !rules_) {
        return kNoEntity;
    }
    const std::string item = lower(std::string(e->value("additionalequipment")));
    const auto def = rules_->item_defs.find(item);
    // "cantdropweapons": its weapon goes with it (Weapon_Drop, 0x1032ceb1).
    if (e->number("cantdropweapons") != 0) {
        return kNoEntity;
    }
    if (def == rules_->item_defs.end() || !def->second.droppable || !def->second.type.starts_with("weapon") ||
        def->second.type.find("hidden") != std::string::npos || def->second.world_model.empty() ||
        lower(def->second.world_model).ends_with("w_null.mdl")) {
        return kNoEntity;
    }
    // A gun holds RandomInt(1, Dropped_Ammo) rounds as an NPC drops it
    // (CBaseCombatCharacter::Weapon_Drop, 0x1032ce40, for FL_NPC; a gun
    // spawns full, CBaseCombatWeapon::Spawn 0x10250ce0).
    int rounds = -1;
    if (keeps_rounds(def->second)) {
        rounds = std::uniform_int_distribution<int>(1, std::max(def->second.dropped_ammo, 1))(sound_rng_);
    }
    return drop_item(item, id, rounds);
}

EntityId World::drop_item(std::string_view item, EntityId who, int rounds) {
    const Entity* e = entity(who);
    const auto def = rules_ ? rules_->item_defs.find(item) : decltype(rules_->item_defs.end()){};
    if (!e || !rules_ || def == rules_->item_defs.end()) {
        return kNoEntity;
    }
    const bool thrown = player_ && player_->id() == who;
    const formats::Vec3 feet = thrown ? player_->feet() : e->position();
    const float yaw = thrown ? player_->facing() : e->yaw();
    const PhysicsShape* shape = physics_shape(formats::normalize_game_path(def->second.world_model));
    if (!shape) {
        // On the floor at their side: a step to its right, or ahead of the player.
        const float r = (thrown ? yaw : yaw - 90.0f) * 0.017453292f;
        const float step = thrown ? 24.0f : 16.0f;
        return lay_item(item, {feet[0] + step * std::cos(r), feet[1] + step * std::sin(r), feet[2]}, yaw, rounds, who);
    }
    // (Under a low ceiling, or sneaking, no higher than there is room for.)
    constexpr float kOver = 35.0f; // 0x10497c78.
    constexpr std::int32_t kStops = contents::Solid | contents::Window | contents::Grate | contents::Moveable;
    const formats::Vec3 low{feet[0], feet[1], feet[2] + 1.0f};
    const Trace up = trace(low, {feet[0], feet[1], feet[2] + kOver}, {0, 0, 0}, {0, 0, 0}, kStops, who);
    const formats::Vec3 from = up.start_solid ? formats::Vec3{feet[0], feet[1], feet[2] + kOver} : up.end;
    // *OpenBL's:* the way it is turned. Beside a wall a long one held across
    // would begin with its end in it: the turn about the upright of eight,
    // nearest to facing as they do, that clears, else on end, which fits
    // where a person stands.
    const auto clears = [&](const formats::Vec3& angles) {
        const Transform pose = angle_pose(from, angles);
        return std::none_of(shape->points.begin(), shape->points.end(), [&](const formats::Vec3& p) {
            return trace(from, pose.apply(p), {0, 0, 0}, {0, 0, 0}, kStops, who).fraction < 1.0f;
        });
    };
    formats::Vec3 angles{0.0f, yaw, 0.0f};
    bool clear = clears(angles);
    for (int k = 1; k < 8 && !clear; ++k) {
        const float turn = static_cast<float>((k + 1) / 2) * 45.0f * (k % 2 != 0 ? 1.0f : -1.0f);
        angles = {0.0f, yaw + turn, 0.0f};
        clear = clears(angles);
    }
    for (const formats::Vec3& on_end : {formats::Vec3{90.0f, yaw, 0.0f}, formats::Vec3{0.0f, yaw, 90.0f}}) {
        if (!clear) {
            angles = on_end;
            clear = clears(angles);
        }
    }
    char origin[96], turned[96];
    std::snprintf(origin, sizeof origin, "%g %g %g", from[0], from[1], from[2]);
    std::snprintf(turned, sizeof turned, "%g %g %g", angles[0], angles[1], angles[2]);
    formats::BspEntityPairs kv{
        {"classname", std::string(item)}, {"origin", origin}, {"angles", turned}, {"model", def->second.world_model}};
    kv.emplace_back("glints", "1"); // (As lay_item's.)
    if (rounds >= 0) {
        kv.emplace_back("rounds", std::to_string(rounds));
    }
    const EntityId dropped = create(std::move(kv));
    spawn(dropped);
    if (physics_.has(dropped)) {
        formats::Vec3 v{};
        if (thrown) {
            const float speed = std::uniform_real_distribution<float>(64.0f, 128.0f)(sound_rng_);
            const formats::Vec3 way = player_->view_direction();
            v = {way[0] * speed, way[1] * speed, way[2] * speed};
        }
        constexpr float kSpin = 200.0f * 0.017453292f;
        physics_.set_velocity(dropped, v, {kSpin, kSpin, kSpin});
    }
    return dropped;
}

bool World::settle_item(EntityId id) {
    constexpr float kHangs = 30.0f;
    Entity* e = entity(id);
    if (!e || !e->classname().starts_with("item_") || e->classname().starts_with("item_container") || e->created() ||
        e->parent() != kNoEntity || !e->value("parentname").empty() ||
        e->value("planted") == "1" || physics_.has(id)) {
        return false;
    }
    const PhysicsShape* shape = physics_shape(formats::normalize_game_path(drawn_model(*e, rules_)));
    if (!shape || shape->points.empty()) {
        return false;
    }
    const formats::Vec3 at = e->position();
    const Transform& pose = prop_map_pose(id);
    float low = at[2];
    for (const formats::Vec3& p : shape->points) {
        low = std::min(low, pose.apply(p)[2]);
    }
    constexpr std::int32_t kStops = contents::Solid | contents::Window | contents::Grate | contents::Moveable;
    const Trace under = trace(at, {at[0], at[1], low - kHangs}, {-2, -2, 0}, {2, 2, 2}, kStops, id);
    if (under.start_solid || under.fraction < 1.0f) {
        return false;
    }
    e->set_value("loose", "1");
    if (!add_prop_collision(id)) {
        return false;
    }
    physics_.wake(id); // (A body begins at rest, as the map's props do.)
    return true;
}

EntityId World::lay_item(std::string_view item, const formats::Vec3& at, float yaw, int rounds, EntityId ignore) {
    const auto def = rules_ ? rules_->item_defs.find(item) : decltype(rules_->item_defs.end()){};
    if (!rules_ || def == rules_->item_defs.end() || def->second.world_model.empty() ||
        lower(def->second.world_model).ends_with("w_null.mdl")) {
        return kNoEntity;
    }
    const formats::Vec3 above{at[0], at[1], at[2] + 36.0f};
    const Trace fall =
        trace(above, {above[0], above[1], above[2] - 128.0f}, {-2, -2, 0}, {2, 2, 2},
              contents::Solid | contents::Window | contents::Grate | contents::Moveable, ignore);
    const formats::Vec3 to = fall.start_solid ? at : fall.end;
    // Resting on its lowest point: a model's origin need not be at its
    // bottom (the tire iron's shaft lies 5.5 units under it, and sank into
    // the ground with only its socket showing).
    float lift = 1.0f;
    if (const auto file = model_file(formats::normalize_game_path(def->second.world_model))) {
        lift = std::max(-file->hull_min[2], 0.0f) + 0.5f;
    }
    char origin[96], angles[64];
    std::snprintf(origin, sizeof origin, "%g %g %g", to[0], to[1], to[2] + lift);
    std::snprintf(angles, sizeof angles, "0 %g 0", yaw);
    formats::BspEntityPairs kv{
        {"classname", std::string(item)}, {"origin", origin}, {"angles", angles}, {"model", def->second.world_model}};
    // A weapon dropped (CBaseCombatWeapon's Drop, 0x10252a90) or an item
    // the player could not take (0x101720c6) gets an inspection_node: it
    // glints (sim::item_glints).
    kv.emplace_back("glints", "1");
    if (rounds >= 0) {
        kv.emplace_back("rounds", std::to_string(rounds));
    }
    const EntityId laid = create(std::move(kv));
    spawn(laid);
    return laid;
}

void World::item_gained(std::string_view item) {
    std::string name(item), text = "Item Gained: %s";
    if (rules_) {
        if (const auto def = rules_->item_defs.find(item);
            def != rules_->item_defs.end() && !def->second.print_name.empty()) {
            name = def->second.print_name;
        }
        if (const auto it = rules_->name_tables.find("UIHudFeedbackStrs");
            it != rules_->name_tables.end() && it->second.size() > 3) {
            text = it->second[3];
        }
    }
    if (const auto at = text.find("%s"); at != std::string::npos) {
        text.replace(at, 2, name);
    }
    if (text.size() > 63) { // Its buffer's 63 characters (_snprintf, 0x10174272).
        text.resize(63);
    }
    infobar("Item_Gained", text);
}

bool World::refuse_second_weapon(std::string_view item) {
    const Character* c = player_ ? player_->character() : nullptr;
    const auto def = rules_ ? rules_->item_defs.find(item) : decltype(rules_->item_defs.end()){};
    if (!c || !rules_ || def == rules_->item_defs.end() || !def->second.type.starts_with("weapon_melee")) {
        return false;
    }
    // One that stacks (none of the game's own; the Unofficial Patch's
    // knives, bats and katanas) is held to its stack's limit instead
    // (Character::can_carry_one_more).
    if (def->second.stackable) {
        return false;
    }
    const auto had = c->items.find(std::string(item));
    if (had == c->items.end() || had->second <= 0) {
        return false;
    }
    infobar("Cant_Get_Weapon");
    return true;
}

void World::take_loot(std::string_view item, int rounds) {
    Character* c = player_ ? player_->character() : nullptr;
    if (!c) {
        return;
    }
    // The loot screen's Take is the world pickup (0x10173f90), its sound
    // with it: the item's "pickup" (a blood pack's bloodpack_reload.wav),
    // from the player; a gun already carried gives its rounds instead, with
    // GiveAmmo's sound.
    const auto def = rules_ ? rules_->item_defs.find(item) : decltype(rules_->item_defs.end()){};
    if (!rules_ || def == rules_->item_defs.end() || !keeps_rounds(def->second)) {
        c->add_item(item);
        play_item_sound(*this, item, "pickup", player_->id());
        return;
    }
    const Character::GunTaken taken = c->take_gun(item, rounds);
    if (taken.kept) {
        play_item_sound(*this, item, "pickup", player_->id());
    }
    if (taken.ammo > 0) {
        play_sound(player_->id(), "weapons/misc/ammo_pickup.wav");
    }
    if (taken.left > 0) {
        // OpenBL's: the original takes the gun out of the container before
        // its pickup turns it down (where it ends up was not traced).
        drop_item(item, player_->id(), taken.left);
    }
}

bool World::can_block(EntityId id, const formats::Vec3& from) {
    const Character* c = character(id);
    const Entity* e = entity(id);
    if (!c || !e || dead(*c)) {
        return false;
    }
    const auto item = rules_->item_defs.find(e->value("additionalequipment"));
    if (item == rules_->item_defs.end() || !melee_item(item->second)) {
        return false;
    }
    const formats::Vec3 at = e->position();
    const float yaw = e->yaw() * 3.14159265f / 180.0f;
    return (from[0] - at[0]) * std::cos(yaw) + (from[1] - at[1]) * std::sin(yaw) > 0;
}

void World::revisit(bool level_change) {
    new_game_ = false;
    for (std::size_t i = 0; i < entities_.size(); ++i) { // Revisits may add entities.
        if (!entities_[i]->removed()) {
            entities_[i]->revisit(*this, level_change);
        }
    }
    touch();
}

std::optional<formats::Vec3> World::landmark(std::string_view name) const {
    for (EntityId id : find_by_name(name)) {
        if (entities_[id]->classname() == "info_landmark") {
            return abs_origin(id);
        }
    }
    return std::nullopt;
}

bool World::map_transition(std::string_view landmark, std::string_view trigger, std::string_view map) {
    for (const EntityId id : find(trigger)) {
        Entity* e = entity(id);
        if (e && iequals(e->classname(), "trigger_changelevel")) {
            e->set_value("map", std::string(map));
            e->set_value("landmark", std::string(landmark));
            e->input(*this, "ChangeLevel", landmark, player_ ? player_->id() : kNoEntity, kNoEntity);
            return true;
        }
    }
    return false;
}

void World::travel_to(std::string_view landmark, std::string_view trigger, std::string_view map, bool at_landmark) {
    if (!map_transition(landmark, trigger, map)) {
        request_level_change(map, landmark);
        at_landmark = true;
    }
    if (level_change_ && at_landmark && iequals(level_change_->map, map)) {
        level_change_->at_landmark = true;
    }
}

void World::request_level_change(std::string_view map, std::string_view landmark_name) {
    if (level_change_ || map.empty()) {
        return;
    }
    // The cab's and the sewers' doors: their maps are the travel screens, not
    // maps (OpenBL brings the screen up, as the scripts do).
    if (iequals(map, "taxi") || iequals(map, "sewer_map")) {
        if (scripts_) {
            scripts_->run(iequals(map, "taxi") ? "__main__.FindPlayer().WorldMap(0)" : "__main__.FindPlayer().SewerMap(0)",
                          {});
        }
        return;
    }
    LevelChange change{std::string(map), std::string(landmark_name), {}};
    if (const auto mark = landmark(landmark_name); mark && player_) {
        const auto feet = player_->feet();
        change.offset = {feet[0] - (*mark)[0], feet[1] - (*mark)[1], feet[2] - (*mark)[2]};
    }
    change.cops_outside = cops_.outside();
    change.cops_pursuing = cops_.pursuing() > 0;
    change.cop_alert_left = cops_.alert_left(time_);
    level_change_ = std::move(change);
}

bool World::teleport_player(std::string_view name) {
    const auto found = find_by_name(name);
    if (!player_ || found.empty()) {
        return false;
    }
    // FindEntityByName from the start: the first of the name. Its angles
    // (GetAbsAngles, vtable 0x36c) turn the player and the view; its origin
    // (GetAbsOrigin, 0x364) is set without touching triggers then.
    const Entity& e = *entities_[found.front()];
    player_->teleport(*this, abs_origin(e.id()));
    player_->turn_view(e.yaw());
    return true;
}

bool World::awaits_talk() const {
    if (!awaited_talk_ || time_ >= awaited_talk_->until || !player_ || player_->dead()) {
        return false;
    }
    const Character* c = player_->character();
    return !c || c->current("Health") <= awaited_talk_->damage;
}

void World::await_talk(EntityId landmark) {
    constexpr double kLongest = 5.0; // One asked for later is no arrival's.
    constexpr double kThink = 0.5;   // And the speaker's own think to begin it.
    awaited_talk_.reset();
    for (auto events = events_; !events.empty(); events.pop()) {
        const Event& e = events.top();
        if (e.time > time_ + kLongest) {
            break;
        }
        if (e.script || e.caller != landmark ||
            (!iequals(e.input, "StartPlayerDialog") && !iequals(e.input, "StartPlayerDialogRemote"))) {
            continue;
        }
        const auto speakers = find_by_name(e.target);
        if (std::any_of(speakers.begin(), speakers.end(), [&](EntityId id) { return entities_[id]->talks(); })) {
            const Character* c = player_ ? player_->character() : nullptr;
            awaited_talk_ = AwaitedTalk{e.time + kThink, c ? c->current("Health") : 0};
        }
    }
}

Player& World::arrive(const LevelChange& change, Character character, bool crouched) {
    Player& player = spawn_player();
    player.take_stance(crouched);
    player.set_character(std::move(character));
    if (Character* c = player.character()) {
        auto_level(*c); // As at a spawn: the original spawns the player in every map.
        // The last map's stealth volumes are left behind (OpenBL's: the
        // original carries the bonus over; no map ends inside one).
        c->stealth_bonus = 0;
    }
    // The player's arrival (vampire.dll 0x101707c0, with the landmark's
    // name): a landmark with spawnflag 1 (314 of the 347) takes the player
    // to itself, facing its angles, the view too; with spawnflag 2 (14) to
    // itself, facing as before; with neither, the player keeps where it
    // stood relative to the last map's. Then the landmark's OnEnterMapHere
    // fires, the player its activator (the haven's radio turned off). To
    // itself: where it is now (GetAbsOrigin). Griffith Park's two ride on the
    // cable car, which stands up the line when the player comes back to
    // sp_observatory_1. (Until 2027-01-01 its place in the map: the station.)
    Entity* mark_entity = nullptr;
    for (EntityId id : find_by_name(change.landmark)) {
        if (entities_[id]->classname() == "info_landmark") {
            mark_entity = entities_[id].get();
            break;
        }
    }
    if (mark_entity && (change.at_landmark || (mark_entity->spawnflags() & 1) != 0)) {
        player.teleport(*this, abs_origin(mark_entity->id()));
        player.turn_view(mark_entity->yaw());
    } else if (mark_entity && (mark_entity->spawnflags() & 2) != 0) {
        player.teleport(*this, abs_origin(mark_entity->id()));
    } else if (const auto mark = landmark(change.landmark)) {
        player.teleport(*this, {(*mark)[0] + change.offset[0], (*mark)[1] + change.offset[1],
                                (*mark)[2] + change.offset[2]});
    }
    if (mark_entity) {
        mark_entity->fire_output(*this, "OnEnterMapHere", player.id());
        await_talk(mark_entity->id());
        // The cops that came along (CBasePlayer, 0x1017f170, the landmark its
        // own activator): the cars for those a cop wait area left waiting
        // outside (none; one car for 1 or 2; two for 3 or 4; none for more),
        // OnCopsInPursuit if cops were chasing, OnHeightenedAlert during the
        // alert. The hubs' landmarks unhide their parked cop cars and makers
        // by these.
        const int outside = change.cops_outside;
        mark_entity->fire_output(*this,
                                 outside == 1 || outside == 2   ? "OnSpawnOneCopCar"
                                 : outside == 3 || outside == 4 ? "OnSpawnTwoCopCars"
                                                                : "OnSpawnNoCopCars",
                                 mark_entity->id());
        if (change.cops_pursuing) {
            mark_entity->fire_output(*this, "OnCopsInPursuit", mark_entity->id());
        }
        if (change.cop_alert_left >= 0) {
            mark_entity->fire_output(*this, "OnHeightenedAlert", mark_entity->id());
        }
    }
    if (change.at_start || (change.at_landmark && !mark_entity)) {
        // The player start, where a visited map's player may not be; the one
        // shipped map without one (la_malkavian_3): its first landmark.
        const Entity* start = nullptr;
        for (const char* kind : {"info_player_start", "info_landmark"}) {
            const auto all = find_by_class(kind);
            if (!start && !all.empty()) {
                start = entity(all.front());
            }
        }
        if (start) {
            const formats::Vec3 at = start->origin();
            player.teleport(*this, {at[0], at[1], at[2] + 1.0f});
            player.turn_view(start->yaw());
        }
    }
    cops_.arrived(*this, change.cop_alert_left);
    // (0x10170958, then 0x10170a0b.)
    area_changed(*this);
    announce_cops(*this);
    // Arriving in the next map's door back must not take the player back.
    touch_volumes(false);
    touch();
    return player;
}

EntityId World::use(EntityId activator, const formats::Vec3& eye, const formats::Vec3& direction) {
    // Carrying something with the physics hand, use lets it go.
    if (player_ && activator == player_->id() && physics_.carried()) {
        const EntityId held = physics_.carried()->body;
        physics_.drop(*this);
        return held;
    }
    // The original's order (CBasePlayer::PlayerUse, vampire.dll 0x10167850):
    // the entity in use (pressing use again stops planting, or picking a
    // lock, or dancing, wherever the player looks), what is looked at, then
    // the bomb site stood in, else the dance floor (0x10167a26: the floor
    // only when there is no site).
    EntityId target = planting_ != kNoEntity      ? planting_
                      : lockpicking_ != kNoEntity ? lockpicking_
                      : dancing_ != kNoEntity     ? dancing_
                                                  : use_target(activator, eye, direction);
    // (Not what lets go of something begun: that is never refused.)
    const bool ask = player_ && activator == player_->id() && planting_ == kNoEntity && lockpicking_ == kNoEntity &&
                     dancing_ == kNoEntity;
    if (ask && target != kNoEntity && !may_use(target)) {
        return kNoEntity;
    }
    Entity* e = entity(target);
    if (!e || !e->use(*this, activator)) {
        const Entity* site = entity(bomb_site_);
        const EntityId floor = site && !site->removed() ? bomb_site_ : dance_floor_;
        Entity* f = entity(floor);
        if (!f || f->removed() || !player_ || activator != player_->id() || (ask && !may_use(floor)) ||
            !f->use(*this, activator)) {
            return kNoEntity;
        }
        target = floor;
    }
    if (player_ && activator == player_->id()) {
        perception_.note_player_action(kObfuscateUsing); // Breaks Obfuscate below level 5.
        tell({Happening::Kind::Used, target, activator, 0, 0, {}});
    }
    return target;
}

EntityId World::use_target(EntityId activator, const formats::Vec3& eye, const formats::Vec3& direction) const {
    constexpr float kReach = 96.0f; // Source's use distance is about 80 units.
    const formats::Vec3 end{eye[0] + direction[0] * kReach, eye[1] + direction[1] * kReach,
                            eye[2] + direction[2] * kReach};
    // What the ray hits first: a wall stops it. (The original's use search
    // traces with its own mask, contents::Use: player clips let it by.)
    const Trace hit = trace(eye, end, {0, 0, 0}, {0, 0, 0}, contents::Use, activator);
    float best = hit.fraction * kReach;
    EntityId target = hit.entity >= 0 ? static_cast<EntityId>(hit.entity) : kNoEntity;
    // Whether `e` is seen from the eye: the line to it reaches it, hitting
    // nothing on the way or only `e` (the original's
    // CBaseEntity::PassesFindEntityFOVTrace, vampire.dll 0x100a5070, asked
    // of each entity its use search finds about the player:
    // CBaseCombatCharacter::FindEntityFOV, 0x10341c30). Traced to the middle
    // of its model's bounds as posed (WorldSpaceCenter, where that search
    // measures to; a door knob's stands off the door's face, its origin on
    // it), a character to its use point. So nothing is used through a wall
    // or a door: a knob on a door's far side never. An item lying about is
    // measured by its playermodel: hw_netcafe_1's HorrorTape_2 has its
    // origin 2.5 units inside the top of the table it lies on, the middle of
    // its model 1 unit above it.
    const auto middle = [&](const Entity& e, const formats::Vec3& use_at, const std::optional<Transform>& moved) {
        formats::Vec3 at = use_at;
        if (const std::string model = drawn_model(e, rules_);
            !npc_characters_.contains(e.id()) && !model.empty() && !model.starts_with('*')) {
            if (const auto file = model_file(formats::normalize_game_path(model));
                file && file->hull_max[0] > file->hull_min[0]) {
                Transform pose = prop_map_pose(e.id());
                if (moved) {
                    pose = moved->after(pose);
                }
                at = pose.apply({(file->hull_min[0] + file->hull_max[0]) * 0.5f,
                                 (file->hull_min[1] + file->hull_max[1]) * 0.5f,
                                 (file->hull_min[2] + file->hull_max[2]) * 0.5f});
            }
        }
        return at;
    };
    constexpr float kItemBox = 16.0f; // Half of it.
    const auto seen = [&](const Entity& e, const formats::Vec3& at) {
        const Trace t = trace(eye, at, {0, 0, 0}, {0, 0, 0}, contents::Use, activator);
        if (t.fraction >= 1.0f || t.entity == static_cast<std::int32_t>(e.id())) {
            return true;
        }
        // An item lying inside a static prop's collision, which is often one
        // solid piece down to the floor (the watch under a bench in Prelude
        // II's bp_chase_1). The original makes an item's box at least 8
        // units each way, 8 more for what touches it, and gives it a body
        // that is awake (FallInit, 0x1024f840): the prop pushes it out.
        // *OpenBL's:* it stays where the map has it, and is reached where
        // the line enters the prop within that box: from an open side, not
        // through the seat above it, nor through a wall.
        if (t.entity >= 0 || !e.classname().starts_with("item_")) {
            return false;
        }
        for (int a = 0; a < 3; ++a) {
            if (std::abs(t.end[a] - at[a]) > kItemBox) {
                return false;
            }
        }
        constexpr std::int32_t kBrushes = contents::Use | contents::SkipProps;
        return trace(at, at, {0, 0, 0}, {0, 0, 0}, contents::Use, activator).start_solid &&
               trace(eye, at, {0, 0, 0}, {0, 0, 0}, kBrushes, activator).fraction >= 1.0f;
    };
    // A taxi's driver is solid in the original, as anyone is: its search meets
    // their box (a standing person's) where it stands out of the car's side
    // window, or sees the point of it nearest the eye (0x103420c9). OpenBL
    // keeps drivers out of the way (npc_solid_class), so one whose use point
    // is out of sight is asked for that point. It matters in the Unofficial
    // Patch's maps, whose taxis are solid (`solid` 6): the line to the use
    // point ends at the door.
    const auto driver_seen = [&](const Entity& e) {
        if (!iequals(e.classname(), "npc_VTaxiDriver")) {
            return false;
        }
        const NpcHull hull = npc_hull(e);
        const formats::Vec3 stands = e.position();
        formats::Vec3 nearest{};
        for (std::size_t k = 0; k < 3; ++k) {
            nearest[k] = std::clamp(eye[k], stands[k] + hull.mins[k], stands[k] + hull.maxs[k]);
        }
        return seen(e, nearest);
    };
    // Small props near the ray, nearer than what it hit, and seen: the one
    // whose middle is the least angle off the view, as the original's search
    // keeps the greatest cosine (0x103420b4). (Until 2026-12-25 the nearest
    // to the eye along the view: of a lift's buttons, one the player was not
    // looking at.)
    const float limit = best;
    float straightest = -std::numeric_limits<float>::infinity();
    for (const auto& e : entities_) {
        if (e->removed() || e->hidden()) {
            continue;
        }
        // Nowhere near (no use point is further from its entity than a
        // talker's chest, no radius over 32): passed over before asking
        // what it is, which reads its keys. A use point is reckoned from
        // the entity's map origin or, a body's, from where it stands, and
        // moved from there: both places are looked at.
        const auto moved = render_transform(e->id());
        constexpr float kNear = kReach + 32.0f + 64.0f;
        const auto far = [&](const formats::Vec3& from) {
            const formats::Vec3 p = moved ? moved->apply(from) : from;
            return std::abs(p[0] - eye[0]) > kNear || std::abs(p[1] - eye[1]) > kNear || std::abs(p[2] - eye[2]) > kNear;
        };
        if (far(e->origin()) && far(e->position())) {
            continue;
        }
        const float radius = e->use_radius();
        if (radius <= 0) {
            continue;
        }
        formats::Vec3 o = e->use_point();
        if (moved) {
            o = moved->apply(o);
        }
        const formats::Vec3 w{o[0] - eye[0], o[1] - eye[1], o[2] - eye[2]};
        const float along = w[0] * direction[0] + w[1] * direction[1] + w[2] * direction[2];
        // (An item within a prop may lie further in: seen() tells.)
        const float in = e->classname().starts_with("item_") ? kItemBox : 0.0f;
        if (along < 0 || along > std::min(limit + in, kReach) + radius) {
            continue;
        }
        const float off = w[0] * w[0] + w[1] * w[1] + w[2] * w[2] - along * along;
        if (off > radius * radius) {
            continue;
        }
        const formats::Vec3 at = middle(*e, o, moved);
        const formats::Vec3 m{at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
        const float length = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
        const float cosine = length > 1e-3f ? (m[0] * direction[0] + m[1] * direction[1] + m[2] * direction[2]) / length : 1.0f;
        if (cosine > straightest && (seen(*e, at) || driver_seen(*e))) {
            straightest = cosine;
            target = e->id();
        }
    }
    // Where the view enters the bounds of what `e` is drawn with, as posed,
    // `grow` wider each way, within `reach`; and the point of those bounds
    // nearest the eye.
    struct Entry {
        float at = 0;
        formats::Vec3 nearest{};
    };
    const auto into_bounds = [&](const Entity& e, const std::optional<Transform>& moved, float reach,
                                 float grow) -> std::optional<Entry> {
        const std::string model = drawn_model(e, rules_);
        const auto file = model.empty() || model.starts_with('*') ? nullptr
                                                                  : model_file(formats::normalize_game_path(model));
        if (!file || !(file->hull_max[0] >= file->hull_min[0])) {
            return std::nullopt;
        }
        Transform pose = prop_map_pose(e.id());
        if (moved) {
            pose = moved->after(pose);
        }
        // The line in the model's space (the pose turns without scaling: its
        // rotation's transpose undoes it), then the slab test.
        const auto& r = pose.rotation;
        const formats::Vec3 d0{eye[0] - pose.translation[0], eye[1] - pose.translation[1], eye[2] - pose.translation[2]};
        const formats::Vec3 a{r[0] * d0[0] + r[3] * d0[1] + r[6] * d0[2], r[1] * d0[0] + r[4] * d0[1] + r[7] * d0[2],
                              r[2] * d0[0] + r[5] * d0[1] + r[8] * d0[2]};
        const formats::Vec3 v{r[0] * direction[0] + r[3] * direction[1] + r[6] * direction[2],
                              r[1] * direction[0] + r[4] * direction[1] + r[7] * direction[2],
                              r[2] * direction[0] + r[5] * direction[1] + r[8] * direction[2]};
        float lo = 0.0f, hi = reach;
        formats::Vec3 closest{};
        for (int k = 0; k < 3; ++k) {
            const float mn = file->hull_min[k] - grow, mx = file->hull_max[k] + grow;
            closest[k] = std::clamp(a[k], mn, mx);
            if (std::abs(v[k]) < 1e-6f) {
                if (a[k] < mn || a[k] > mx) {
                    return std::nullopt;
                }
                continue;
            }
            float t0 = (mn - a[k]) / v[k], t1 = (mx - a[k]) / v[k];
            if (t0 > t1) {
                std::swap(t0, t1);
            }
            lo = std::max(lo, t0);
            hi = std::min(hi, t1);
        }
        if (lo > hi) {
            return std::nullopt;
        }
        return Entry{lo, pose.apply(closest)};
    };
    // Nothing usable yet: a prop whose origin and middle are both out of
    // sight, by the nearest point of its bounds, which the original's search
    // turns to when the middle will not do (0x103420c9: the entity's
    // collision's CalcNearestPoint, 0x100dd000). Prelude II's church has its
    // bed so: the origin is under the floor, the middle inside the grate
    // brush laid over the mattress. *OpenBL's:* only when its own search
    // above finds nothing to use, and the view has to pass through the
    // bounds; the original asks its 15 degrees of that point.
    if (const Entity* so_far = target == kNoEntity ? nullptr : entity(target);
        !so_far || so_far->removed() || !so_far->can_use()) {
        float entered = limit;
        for (const auto& e : entities_) {
            if (e->removed() || e->hidden() || e->use_radius() <= 0 || !e->can_use() || e->talks()) {
                continue;
            }
            const auto moved = render_transform(e->id());
            const formats::Vec3 o = moved ? moved->apply(e->origin()) : e->origin();
            constexpr float kNear = kReach + 128.0f;
            if (std::abs(o[0] - eye[0]) > kNear || std::abs(o[1] - eye[1]) > kNear || std::abs(o[2] - eye[2]) > kNear) {
                continue;
            }
            const auto in = into_bounds(*e, moved, entered, 0.0f);
            if (!in || in->at <= 0.0f) {
                continue; // (Standing inside them, no point of them is before the eye.)
            }
            const Trace t = trace(eye, in->nearest, {0, 0, 0}, {0, 0, 0}, contents::Use, activator);
            if (t.fraction >= 1.0f || t.entity == static_cast<std::int32_t>(e->id())) {
                entered = in->at;
                target = e->id();
            }
        }
    }
    // What stands in for it (Entity::use_entity, the original's virtual
    // 0x98): a door's knob on the player's side, a locked container's lock.
    // So a door and its knobs are one thing to use.
    if (target != kNoEntity && target < entities_.size() && !entities_[target]->removed()) {
        target = entities_[target]->use_entity(*this, activator);
    }
    // Nothing to use found: someone to talk to, or a weapon to pick up,
    // further along the view. The original's search (0x10167470), after
    // what is about the player (within 80 units and its use arc), traces
    // 160 units along the view (eye + forward × 80 × 2) for an NPC that will
    // talk (CanTalk) or a weapon the player may take (their virtual 0x5f8,
    // 0x10177210: a melee weapon they own is refused, with Cant_Get_Weapon's
    // notice), then again with a mask without windows and debris
    // (0x2004089: an NPC behind a pane of glass or a fallen crate) for an
    // NPC that will talk alone. Its own further reach is DIST:DIALOG's 160,
    // the walk-up's. *OpenBL's:* its search above keeps its own shape for
    // things to use; these traces add what is beyond it. A weapon lying
    // about is not solid to OpenBL's traces: the line is tested against its
    // model's bounds as posed (a unit wider each way, for a blade lying
    // flat), nearer than what the first trace hits. One the player may not
    // take is found all the same: using it gives the notice (ItemPickup's
    // use, as the original's BumpWeapon asks the same), where the original
    // gives it and goes on to the second trace.
    const Entity* found = target == kNoEntity ? nullptr : entity(target);
    if (!found || found->removed() || !found->can_use()) {
        constexpr float kFarReach = 160.0f;
        const formats::Vec3 far{eye[0] + direction[0] * kFarReach, eye[1] + direction[1] * kFarReach,
                                eye[2] + direction[2] * kFarReach};
        const auto talker = [&](const Trace& t) {
            const Entity* npc = t.entity >= 0 ? entity(static_cast<EntityId>(t.entity)) : nullptr;
            return npc && !npc->removed() && npc->talks() && dynamic_cast<const Npc*>(npc) &&
                           talk_refusal(npc->id(), true).empty()
                       ? npc->id()
                       : kNoEntity;
        };
        const Trace first = trace(eye, far, {0, 0, 0}, {0, 0, 0}, contents::Use, activator);
        // The nearest weapon the line passes through before that.
        float weapon_at = first.fraction * kFarReach;
        EntityId weapon = kNoEntity;
        for (const auto& e : entities_) {
            if (e->removed() || e->hidden() || !e->classname().starts_with("item_w_") || !e->can_use() ||
                e->use_radius() <= 0) {
                continue;
            }
            const auto moved = render_transform(e->id());
            const formats::Vec3 o = moved ? moved->apply(e->origin()) : e->origin();
            constexpr float kNear = kFarReach + 64.0f;
            if (std::abs(o[0] - eye[0]) > kNear || std::abs(o[1] - eye[1]) > kNear || std::abs(o[2] - eye[2]) > kNear) {
                continue;
            }
            // (A unit wider each way.)
            if (const auto in = into_bounds(*e, moved, weapon_at, 1.0f); in && in->at < weapon_at) {
                weapon_at = in->at;
                weapon = e->id();
            }
        }
        if (weapon != kNoEntity) {
            return weapon;
        }
        if (const EntityId npc = talker(first); npc != kNoEntity) {
            return npc;
        }
        // CONTENTS_OPAQUE besides (0x80).
        const Trace second = trace(eye, far, {0, 0, 0}, {0, 0, 0},
                                   contents::Solid | contents::Grate | contents::Opaque | contents::Moveable |
                                       contents::Monster,
                                   activator);
        if (const EntityId npc = talker(second); npc != kNoEntity) {
            return npc;
        }
    }
    return target;
}

bool World::use_choice(EntityId activator, EntityId target, const formats::Vec3& eye) const {
    constexpr float kBeside = 24.0f;
    const auto small = [&](const Entity& e) {
        return !e.removed() && !e.hidden() && !e.talks() && !npc_characters_.contains(e.id()) &&
               !e.classname().starts_with("prop_doorknob") && !e.classname().starts_with("func_door") &&
               !e.classname().starts_with("prop_door");
    };
    const auto middle = [&](EntityId id) -> std::optional<formats::Vec3> {
        const auto box = entity_box(id);
        if (!box) {
            return std::nullopt;
        }
        return formats::Vec3{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                             (box->first[2] + box->second[2]) * 0.5f};
    };
    const Entity* it = target == kNoEntity ? nullptr : entity(target);
    const auto at = it && small(*it) ? middle(target) : std::nullopt;
    if (!at) {
        return false;
    }
    const bool carried = grab_prop(target);
    for (const auto& e : entities_) {
        if (e->id() == target || (!e->can_use() && !grab_prop(e->id()))) {
            continue;
        }
        // (Far off by its map place and by where it stands: passed over
        // before anything is asked of its model.)
        const auto far = [&](const formats::Vec3& p) {
            constexpr float kNear = 160.0f;
            return std::abs(p[0] - (*at)[0]) > kNear || std::abs(p[1] - (*at)[1]) > kNear || std::abs(p[2] - (*at)[2]) > kNear;
        };
        const bool brush = e->value("model").starts_with('*'); // Its origin may be the map's.
        if (!small(*e) || (!brush && far(e->origin()) && far(e->position()))) {
            continue;
        }
        if ((carried && grab_prop(e->id())) || e->use_entity(*this, activator) == target ||
            it->use_entity(*this, activator) == e->id()) {
            continue; // (A locked container and its lock are one thing.)
        }
        const auto other = middle(e->id());
        if (!other || std::hypot((*other)[0] - (*at)[0], (*other)[1] - (*at)[1], (*other)[2] - (*at)[2]) > kBeside ||
            !use_icon(e->id())) {
            continue;
        }
        const Trace t = trace(eye, *other, {0, 0, 0}, {0, 0, 0}, contents::Use, activator);
        if (t.fraction >= 1.0f || t.entity == static_cast<std::int32_t>(e->id())) {
            return true;
        }
    }
    return false;
}

void World::update_touches() {
    touch_volumes(true);
}

void World::touch_volumes(bool fire) {
    if (!player_) {
        return;
    }
    const EntityId who = player_->id();
    // The map's last trigger first and its first last, as engine.dll touches
    // them: a thing newly placed goes to the head of its cell's list
    // (0x2000ef70), which is walked from there, and the touches come in that
    // order (0x20112230). It tells where two pushes in water overlap, each
    // setting the velocity: the one listed first in the map wins
    // (docs/scripting/triggers.md#pushes-trigger_push).
    for (std::size_t i = triggers_.size(); i-- > 0;) {
        TouchVolume& v = triggers_[i];
        Trigger& t = *v.trigger;
        if (!fire && !t.changes_level()) {
            continue;
        }
        bool inside = false;
        if (t.active() && t.accepts(*this, who)) {
            Transform pose = Transform::translate(t.origin());
            if (const auto moved = render_transform(t.id())) {
                pose = moved->after(pose);
            }
            const auto feet = player_->feet();
            inside = collision_->trace_moved(v.model, pose, feet, feet, player_->mins(), player_->maxs(), contents::Any)
                         .start_solid;
        }
        if (!fire) {
            v.touched = inside;
        } else if (inside && !v.touched) {
            v.touched = true;
            t.start_touch(*this, who);
        } else if (inside) {
            t.touching(*this, who);
        } else if (v.touched) {
            v.touched = false;
            t.end_touch(*this, who);
        }
    }
}


namespace {

// What stops an NPC a brush pushes: what stops its steps (npc_walk.cpp's),
// and whoever stands there.
constexpr std::int32_t kNpcPushMask = contents::Solid | contents::Window | contents::Grate | contents::Moveable |
                                      contents::MonsterClip | contents::Monster;

} // namespace

void World::push_npcs(EntityId brush, std::size_t model, const Transform& before, const Transform& now,
                      std::vector<EntityId>& carried, std::vector<std::pair<EntityId, EntityId>>& pinned,
                      std::vector<std::pair<EntityId, EntityId>>& crushed) {
    const Entity& e = *entities_[brush];
    const Transform origin = Transform::translate(e.origin());
    const auto& m = bsp_.models[model];
    const formats::Vec3 centre = now.after(origin).apply(
        {(m.mins[0] + m.maxs[0]) * 0.5f, (m.mins[1] + m.maxs[1]) * 0.5f, (m.mins[2] + m.maxs[2]) * 0.5f});
    float reach = 0;
    for (int k = 0; k < 3; ++k) {
        reach += (m.maxs[k] - m.mins[k]) * (m.maxs[k] - m.mins[k]) * 0.25f;
    }
    reach = std::sqrt(reach) + 8.0f;
    const Transform delta = now.after(inverse(before));
    for (const EntityId id : npc_solids()) {
        Entity& npc = *entities_[id];
        if (npc.removed() || npc.hidden() || npc.parent() != kNoEntity) {
            continue; // (One parented to something is carried by it.)
        }
        const formats::Vec3 at = npc.position();
        const NpcHull hull = npc_hull(npc);
        float near = 0;
        for (int k = 0; k < 3; ++k) {
            const float d = std::max({centre[k] - (at[k] + hull.maxs[k]), at[k] + hull.mins[k] - centre[k], 0.0f});
            near += d * d;
        }
        if (near > reach * reach) {
            continue;
        }
        const Character* c = character(id);
        if (c && (dead(*c) || c->paired)) {
            continue; // (One in a paired act stands where the act has them.)
        }
        const auto swept = [&](const Transform& motion, const formats::Vec3& a, const formats::Vec3& b) {
            return collision_->trace_moved(model, motion.after(origin), a, b, hull.mins, hull.maxs,
                                           kNpcPushMask & ~contents::Monster);
        };
        const auto inside = [&](const Transform& motion, const formats::Vec3& p) { return swept(motion, p, p).start_solid; };
        const bool was_inside = inside(before, at);
        if (was_inside) {
            if (e.crush_damage() != 0.0f && inside(now, at)) {
                crushed.emplace_back(brush, id);
            }
            continue;
        }
        // Standing on it (it was under them before it moved), unless
        // another part of the same lift has carried them this step.
        bool riding = false;
        if (std::find(carried.begin(), carried.end(), id) == carried.end()) {
            const Trace under = swept(before, {at[0], at[1], at[2] + 1.0f}, {at[0], at[1], at[2] - 2.0f});
            riding = !under.start_solid && under.fraction < 1.0f && under.normal[2] > 0.7f;
        }
        if (!riding && !inside(now, at)) {
            continue;
        }
        const formats::Vec3 to = delta.apply(at);
        // Swept there past the brush and its family, never into the world;
        // held by the floor or a step (OpenBL's: the original's push is the
        // one sweep), over it, 18 units up at most.
        Trace t = trace(at, to, hull.mins, hull.maxs, kNpcPushMask, id, brush);
        formats::Vec3 end = t.start_solid ? at : t.end;
        if (t.start_solid || t.fraction < 1.0f) {
            constexpr float kStep = 18.0f;
            const formats::Vec3 up{at[0], at[1], at[2] + kStep}, over{to[0], to[1], std::max(at[2], to[2]) + kStep};
            if (const Trace a = trace(up, over, hull.mins, hull.maxs, kNpcPushMask, id, brush);
                !a.start_solid && a.fraction >= 1.0f) {
                const Trace down = trace(over, to, hull.mins, hull.maxs, kNpcPushMask, id, brush);
                end = down.end;
            }
        }
        if (end != at) {
            const float turn = riding ? std::atan2(delta.rotation[3], delta.rotation[0]) * 57.29577951308232f : 0.0f;
            npc.place(*this, end, npc.yaw() + turn);
        }
        if (riding) {
            carried.push_back(id);
        }
        if (inside(now, end)) {
            pinned.emplace_back(brush, id);
        }
    }
}

void World::push_characters(double seconds) {
    player_carried_ = {};
    // Source's pushers (SV_Push, SV_PushRotate; CPhysicsPushedEntities): a
    // solid brush entity that moved carries the player standing on it, and
    // shoves the player it moved into, by its own motion over the step, so
    // the player keeps its place against it (a fan's blade sweeps the
    // player along its face, off which they fall through the gap). A player
    // already inside it before it moved is left (nothing to keep).
    const auto same = [](const Transform& a, const Transform& b) {
        for (std::size_t i = 0; i < 9; ++i) {
            if (std::abs(a.rotation[i] - b.rotation[i]) > 1e-6f) {
                return false;
            }
        }
        for (std::size_t i = 0; i < 3; ++i) {
            if (std::abs(a.translation[i] - b.translation[i]) > 1e-4f) {
                return false;
            }
        }
        return true;
    };
    // Whom each could not push clear, and whom it moves on into: told once
    // all have moved.
    std::vector<std::pair<EntityId, EntityId>> pinned, crushed;
    std::vector<EntityId> carried;
    for (const auto& [id, model] : solid_brushes_) {
        const Entity& e = *entities_[id];
        const Transform now = render_transform(id).value_or(Transform{});
        const auto [it, fresh] = brush_poses_.try_emplace(id, now);
        if (fresh) {
            continue;
        }
        const Transform before = it->second;
        it->second = now;
        if (!e.removed() && !e.hidden() && !same(before, now) && !physics_.has(id)) {
            // It pushes the props it moves into too (a door swung into a
            // stack of cars).
            physics_.push_by_brush(*this, id, model, before, now, seconds);
            push_npcs(id, model, before, now, carried, pinned, crushed);
        }
        if (!player_ || player_->dead() || e.removed() || e.hidden() || same(before, now)) {
            continue;
        }
        const formats::Vec3 feet = player_->feet();
        const Transform origin = Transform::translate(e.origin());
        const auto inside = [&](const Transform& motion) {
            return collision_->trace_moved(model, motion.after(origin), feet, feet, player_->mins(), player_->maxs(),
                                           contents::PlayerSolid)
                .start_solid;
        };
        const bool riding = player_->ground_entity() == id;
        if (!riding && (!inside(now) || inside(before))) {
            if (e.crush_damage() != 0.0f && player_->passing_through() == id && inside(now)) {
                crushed.emplace_back(id, player_->id());
            }
            continue;
        }
        // Swept there, past the brush itself: never into the world.
        const formats::Vec3 to = now.after(inverse(before)).apply(feet);
        const Trace t = trace(feet, to, player_->mins(), player_->maxs(), contents::PlayerSolid, player_->id(), id);
        if (!t.start_solid) {
            player_->shove(*this, t.end);
            for (std::size_t k = 0; k < 3; ++k) {
                player_carried_[k] += t.end[k] - feet[k];
            }
        }
        // Pinned (held back by the world, still inside it): the player slips
        // through it, their own moves passing it until clear (OpenBL's: what
        // the footage of the original shows at hw_warrens_4's fan, where a
        // Source pusher would stall).
        if (inside(now)) {
            player_->pass_through(id);
            pinned.emplace_back(id, player_->id());
        }
    }
    // Blocked by whom it pins (Source's pusher calls the pusher's Blocked as
    // a push fails): it hurts them, and a door fires OnBlockedClosing and
    // goes back.
    const auto crush = [this](EntityId brush, EntityId who) {
        const float points = entities_[brush]->crush_damage();
        if (points == 0.0f) {
            return;
        }
        // At the original's ticks, however often the brush is moved.
        const auto [last, first] = crushed_at_.try_emplace({brush, who}, time_);
        if (!first && time_ - last->second < 1.0 / 66.0 - 1e-6) {
            return;
        }
        last->second = time_;
        if (player_ && who == player_->id()) {
            player_->hurt_unsoaked(*this, points, damage_bits::Crush, brush);
        } else if (!werewolf_class(entities_[who]->classname())) {
            // (The telescope's doors kill the werewolf by their trap alone:
            // docs/scripting/werewolf.md#it-can-be-killed.)
            hurt_npc(who, points, damage_bits::Crush, brush);
        }
    };
    for (const auto& [brush, who] : crushed) {
        crush(brush, who);
    }
    for (const auto& [brush, who] : pinned) {
        crush(brush, who);
        entities_[brush]->blocked(*this, who);
    }
}

const Transform& World::prop_map_pose(EntityId id) const {
    const auto it = prop_map_poses_.find(id);
    if (it != prop_map_poses_.end()) {
        return it->second;
    }
    const Entity& e = *entities_[id];
    formats::Vec3 angles{};
    std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    return prop_map_poses_.emplace(id, angle_pose(e.origin(), angles)).first->second;
}

std::optional<std::pair<formats::Vec3, formats::Vec3>> World::prop_box(EntityId id) const {
    const auto it = prop_groups_.find(id);
    if (it == prop_groups_.end()) {
        // A brush entity: its model's bounds, posed.
        const Entity* e = entity(id);
        const std::string_view model = e ? e->value("model") : std::string_view();
        if (model.size() < 2 || model[0] != '*') {
            return std::nullopt;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index == 0 || index >= bsp_.models.size()) {
            return std::nullopt;
        }
        const auto& m = bsp_.models[index];
        Transform pose = Transform::translate(e->origin());
        if (const auto moved = render_transform(id)) {
            pose = moved->after(pose);
        }
        formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
        for (int c = 0; c < 8; ++c) {
            const formats::Vec3 corner =
                pose.apply({(c & 1) ? m.maxs[0] : m.mins[0], (c & 2) ? m.maxs[1] : m.mins[1], (c & 4) ? m.maxs[2] : m.mins[2]});
            for (int k = 0; k < 3; ++k) {
                lo[k] = std::min(lo[k], corner[k]);
                hi[k] = std::max(hi[k], corner[k]);
            }
        }
        return std::pair{lo, hi};
    }
    Transform pose = prop_map_pose(id);
    if (const auto moved = render_transform(id)) {
        pose = moved->after(pose);
    }
    const auto [glo, ghi] = collision_->group_bounds(it->second);
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (int c = 0; c < 8; ++c) {
        const formats::Vec3 corner =
            pose.apply({(c & 1) ? ghi[0] : glo[0], (c & 2) ? ghi[1] : glo[1], (c & 4) ? ghi[2] : glo[2]});
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], corner[k]);
            hi[k] = std::max(hi[k], corner[k]);
        }
    }
    return std::pair{lo, hi};
}

std::optional<std::pair<formats::Vec3, formats::Vec3>> World::entity_box(EntityId id) const {
    const Entity* e = entity(id);
    if (!e) {
        return std::nullopt;
    }
    const std::string model = drawn_model(*e, rules_);
    if (model.starts_with('*')) {
        return prop_box(id);
    }
    const auto file = model.empty() ? nullptr : model_file(formats::normalize_game_path(model));
    if (!file || !(file->hull_max[0] > file->hull_min[0])) {
        return std::nullopt;
    }
    Transform pose = prop_map_pose(id);
    if (const auto moved = render_transform(id)) {
        pose = moved->after(pose);
    }
    formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
    for (int c = 0; c < 8; ++c) {
        const formats::Vec3 corner = pose.apply({(c & 1) ? file->hull_max[0] : file->hull_min[0],
                                                 (c & 2) ? file->hull_max[1] : file->hull_min[1],
                                                 (c & 4) ? file->hull_max[2] : file->hull_min[2]});
        for (int k = 0; k < 3; ++k) {
            lo[k] = std::min(lo[k], corner[k]);
            hi[k] = std::max(hi[k], corner[k]);
        }
    }
    return std::pair{lo, hi};
}

formats::Vec3 World::abs_origin(EntityId id) const {
    const Entity* e = entity(id);
    if (!e) {
        return {};
    }
    const auto moved = render_transform(id);
    return moved ? moved->apply(e->origin()) : e->origin();
}

formats::Vec3 World::world_center(EntityId id) const {
    if (const PhysicsProps::Body* b = physics().body(id)) {
        return {b->x[0], b->x[1], b->x[2]};
    }
    auto box = prop_box(id);
    if (!box) {
        box = entity_box(id);
    }
    if (!box) {
        return abs_origin(id);
    }
    return {(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
            (box->first[2] + box->second[2]) * 0.5f};
}

std::vector<SoundBlocker> World::sound_blockers() const {
    std::vector<SoundBlocker> out;
    out.reserve(solid_brushes_.size());
    for (const auto& [id, model] : solid_brushes_) {
        const Entity& e = *entities_[id];
        if (e.removed() || e.hidden()) {
            continue;
        }
        SoundBlocker b;
        b.model = model;
        b.pose = Transform::translate(e.origin());
        if (const auto door = e.doorway()) {
            b.open = door->open;
            b.pose = door->shut.after(e.rest().value_or(Transform{})).after(b.pose);
            if (const auto carried = carrier(e)) {
                b.pose = carried->after(b.pose);
            }
        } else if (const auto moved = render_transform(id)) {
            b.pose = moved->after(b.pose);
        }
        const formats::BspModel& m = bsp_.models[model];
        for (int corner = 0; corner < 8; ++corner) {
            const formats::Vec3 p = b.pose.apply({corner & 1 ? m.maxs[0] : m.mins[0], corner & 2 ? m.maxs[1] : m.mins[1],
                                                  corner & 4 ? m.maxs[2] : m.mins[2]});
            for (int k = 0; k < 3; ++k) {
                b.lo[k] = corner == 0 ? p[k] : std::min(b.lo[k], p[k]);
                b.hi[k] = corner == 0 ? p[k] : std::max(b.hi[k], p[k]);
            }
        }
        out.push_back(b);
    }
    return out;
}

void World::set_brush_solid(EntityId id, bool solid) {
    const auto it = std::find_if(solid_brushes_.begin(), solid_brushes_.end(), [&](const auto& b) { return b.first == id; });
    if (!solid) {
        if (it != solid_brushes_.end()) {
            unsolid_brushes_.emplace_back(*it);
            solid_brushes_.erase(it);
            lay_out_solids();
        }
        return;
    }
    const auto was = std::find_if(unsolid_brushes_.begin(), unsolid_brushes_.end(), [&](const auto& b) { return b.first == id; });
    if (it == solid_brushes_.end() && was != unsolid_brushes_.end()) {
        solid_brushes_.emplace_back(*was);
        unsolid_brushes_.erase(was);
        lay_out_solids();
    }
}

std::optional<std::pair<formats::Vec3, formats::Vec3>> World::model_bounds(std::string_view model) const {
    const auto file = model_file(formats::normalize_game_path(std::string(model)));
    if (!file) {
        return std::nullopt;
    }
    return std::pair{file->hull_min, file->hull_max};
}

Trace World::trace_prop(EntityId id, const formats::Vec3& start, const formats::Vec3& end) const {
    const auto it = prop_groups_.find(id);
    const Entity* e = entity(id);
    if (const auto brush = brush_bodies_.find(id); brush != brush_bodies_.end() && e && !e->removed() && !e->hidden()) {
        // A brush body: its model as World::trace places it.
        Transform pose = Transform::translate(e->origin());
        if (const auto moved = render_transform(id)) {
            pose = moved->after(pose);
        }
        Trace t = collision_->trace_moved(brush->second, pose, start, end, {0, 0, 0}, {0, 0, 0}, contents::Solid);
        t.entity = static_cast<std::int32_t>(id);
        return t;
    }
    if (it == prop_groups_.end() || !e || e->removed() || e->hidden()) {
        Trace none;
        none.end = end;
        return none;
    }
    Transform pose = prop_map_pose(id);
    if (const auto moved = render_transform(id)) {
        pose = moved->after(pose);
    }
    Trace t = collision_->trace_group(it->second, pose, start, end, {0, 0, 0}, {0, 0, 0}, contents::Solid);
    t.entity = static_cast<std::int32_t>(id);
    return t;
}

std::vector<EntityId> World::props_overlapping(const formats::Vec3& at, const formats::Vec3& mins,
                                               const formats::Vec3& maxs) const {
    std::vector<EntityId> found;
    const float half = 0.5f * std::sqrt((maxs[0] - mins[0]) * (maxs[0] - mins[0]) +
                                        (maxs[1] - mins[1]) * (maxs[1] - mins[1]) +
                                        (maxs[2] - mins[2]) * (maxs[2] - mins[2]));
    const formats::Vec3 mid{at[0] + (mins[0] + maxs[0]) * 0.5f, at[1] + (mins[1] + maxs[1]) * 0.5f,
                            at[2] + (mins[2] + maxs[2]) * 0.5f};
    const auto check = [&](EntityId id, std::size_t group) {
        const PhysicsProps::Body* b = physics_.body(id);
        const Entity& e = *entities_[id];
        if (!b || b->frozen || b->debris || e.removed() || e.hidden() ||
            (physics_.carried() && physics_.carried()->body == id)) {
            return;
        }
        const formats::Vec3 d{b->x[0] - mid[0], b->x[1] - mid[1], b->x[2] - mid[2]};
        const float reach = b->radius + half + 1.0f;
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > reach * reach) {
            return;
        }
        Transform pose = prop_map_pose(id);
        if (const auto moved = render_transform(id)) {
            pose = moved->after(pose);
        }
        if (collision_->trace_group(group, pose, at, at, mins, maxs, contents::PlayerSolid).start_solid) {
            found.push_back(id);
        }
    };
    if (const std::vector<std::uint32_t>* near = solids_near(mid, mid, half)) {
        for (const std::uint32_t i : *near) {
            if (i >= solid_brushes_.size()) {
                check(solid_props_[i - solid_brushes_.size()].first, solid_props_[i - solid_brushes_.size()].second);
            }
        }
    } else {
        for (const auto& [id, group] : solid_props_) {
            check(id, group);
        }
    }
    return found;
}

EntityId World::family(EntityId id) const {
    for (int depth = 0; depth < 16; ++depth) {
        const Entity* e = entity(id);
        if (!e || e->parent() == kNoEntity) {
            break;
        }
        id = e->parent();
    }
    return id;
}

const std::vector<EntityId>& World::npc_solids() const {
    for (; npc_solids_scanned_ < entities_.size(); ++npc_solids_scanned_) {
        if (npc_solid_class(entities_[npc_solids_scanned_]->classname())) {
            npc_solids_.push_back(static_cast<EntityId>(npc_solids_scanned_));
        }
    }
    return npc_solids_;
}

void World::begin_trace_focus() {
    build_trace_focus();
}

bool World::focus_has_surfaces() const {
    if (!focus_.active) {
        return true;
    }
    if (!focus_.npcs.empty() || collision_->focus_has_displacements()) {
        return true;
    }
    return player_ && !player_->removed() && focus_.player;
}

namespace {

// A direction turned by `t`'s rotation alone.
formats::Vec3 turned(const Transform& t, const formats::Vec3& d) {
    const auto& r = t.rotation;
    return {r[0] * d[0] + r[1] * d[1] + r[2] * d[2], r[3] * d[0] + r[4] * d[1] + r[5] * d[2],
            r[6] * d[0] + r[7] * d[1] + r[8] * d[2]};
}

} // namespace

void World::solid_edges(EntityId id, const formats::Vec3& lo, const formats::Vec3& hi, std::int32_t mask, EntityId kin,
                        std::vector<SolidEdge>& out) const {
    thread_local std::vector<Collision::Edge> edges;
    edges.clear();
    collision_->focus_edges(lo, hi, mask, edges);
    for (const Collision::Edge& e : edges) {
        out.push_back({e, -1});
    }
    const EntityId kin_family = kin != kNoEntity ? family(kin) : kNoEntity;
    const bool debris = physics_.any_debris() && !(mask & contents::Debris);
    const auto posed = [&](const Transform& pose, EntityId whose) {
        for (const Collision::Edge& e : edges) {
            const SolidEdge moved{{pose.apply(e.a), pose.apply(e.b), turned(pose, e.n1), turned(pose, e.n2), e.texinfo},
                                  static_cast<std::int32_t>(whose)};
            bool meets = true;
            for (int k = 0; k < 3; ++k) {
                meets = meets && std::max(moved.a[k], moved.b[k]) >= lo[k] && std::min(moved.a[k], moved.b[k]) <= hi[k];
            }
            if (meets) {
                out.push_back(moved);
            }
        }
    };
    for (const TraceFocus::Brush& b : focus_.brushes) {
        if (b.id == id || (kin_family != kNoEntity && b.family == kin_family) || (debris && b.debris) ||
            physics_.has(b.id)) {
            continue;
        }
        edges.clear();
        collision_->model_edges(b.model, mask, edges);
        posed(b.pose, b.id);
    }
    if (!(mask & contents::Solid) || (mask & contents::SkipProps)) {
        return;
    }
    const bool item = item_body(*entities_[id]);
    for (const TraceFocus::Prop& p : focus_.props) {
        const PhysicsProps::Body* body = physics_.body(p.id);
        if (p.id == id || (kin_family != kNoEntity && p.family == kin_family) || (debris && p.debris) ||
            (body && !body->frozen && !(item && body->asleep)) || physics_.apart(id, p.id)) {
            continue;
        }
        edges.clear();
        collision_->group_edges(p.group, edges);
        posed(p.pose, p.id);
    }
}

std::optional<Collision::Cut> World::cut_body(EntityId id, const Transform& now, const Transform& before,
                                              const SolidEdge& edge) const {
    const auto it = prop_groups_.find(id);
    if (it == prop_groups_.end()) {
        return std::nullopt; // (A brush body's points do for it.)
    }
    const Transform in = inverse(now), was = inverse(before);
    auto cut = collision_->cut_group(
        it->second, {in.apply(edge.a), in.apply(edge.b), turned(in, edge.n1), turned(in, edge.n2), edge.texinfo},
        was.apply(edge.a), was.apply(edge.b));
    if (cut) {
        cut->at = now.apply(cut->at);
        cut->normal = turned(now, cut->normal);
    }
    return cut;
}

void World::build_trace_focus() {
    focus_.all_brushes.clear();
    focus_.all_props.clear();
    focus_.all_npcs.clear();
    for (const auto& [id, model] : solid_brushes_) {
        const Entity& e = *entities_[id];
        if (e.removed() || e.hidden()) {
            continue;
        }
        TraceFocus::Brush b;
        b.id = id;
        b.model = model;
        b.pose = Transform::translate(e.origin());
        if (const auto moved = render_transform(id)) {
            b.pose = moved->after(b.pose);
        }
        const auto& m = bsp_.models[model];
        b.centre = b.pose.apply({(m.mins[0] + m.maxs[0]) * 0.5f, (m.mins[1] + m.maxs[1]) * 0.5f,
                                 (m.mins[2] + m.maxs[2]) * 0.5f});
        for (int k = 0; k < 3; ++k) {
            b.radius += (m.maxs[k] - m.mins[k]) * (m.maxs[k] - m.mins[k]) * 0.25f;
        }
        b.radius = std::sqrt(b.radius);
        focus_.all_brushes.push_back(b);
    }
    for (const auto& [id, group] : solid_props_) {
        const Entity& e = *entities_[id];
        if (e.removed() || e.hidden()) {
            continue;
        }
        TraceFocus::Prop p;
        p.id = id;
        p.group = group;
        const std::optional<Transform> moved = render_transform(id);
        p.pose = prop_map_pose(id);
        if (moved) {
            p.pose = moved->after(p.pose);
        }
        // The sphere about its hulls' bounds.
        const auto [glo, ghi] = collision_->group_bounds(group);
        float radius = 0;
        for (int k = 0; k < 3; ++k) {
            radius += (ghi[k] - glo[k]) * (ghi[k] - glo[k]) * 0.25f;
        }
        p.centre = p.pose.apply({(glo[0] + ghi[0]) * 0.5f, (glo[1] + ghi[1]) * 0.5f, (glo[2] + ghi[2]) * 0.5f});
        p.radius = std::sqrt(radius) + 1.0f;
        focus_.all_props.push_back(p);
    }
    for (const EntityId id : npc_solids()) {
        const Entity& e = *entities_[id];
        if (e.removed() || e.hidden()) {
            continue;
        }
        if (e.parent() != kNoEntity && rides_player(id)) {
            continue;
        }
        if (const auto c = npc_characters_.find(id); c != npc_characters_.end() && dead(c->second)) {
            continue;
        }
        focus_.all_npcs.push_back({id, e.position(), npc_hull(e)});
    }
    focus_.table = true;
}

void World::focus_traces(const formats::Vec3& lo, const formats::Vec3& hi) {
    focus_.active = false;
    if (!focus_.table) {
        build_trace_focus(); // (Read now, for this focus alone.)
        focus_.table = false;
    }
    focus_.brushes.clear();
    focus_.props.clear();
    focus_.npcs.clear();
    const auto meets = [&](const formats::Vec3& centre, float radius) {
        for (int k = 0; k < 3; ++k) {
            if (centre[k] + radius < lo[k] || centre[k] - radius > hi[k]) {
                return false;
            }
        }
        return true;
    };
    // (Their families, and what physics makes of them, for the near alone.)
    for (const TraceFocus::Brush& b : focus_.all_brushes) {
        if (meets(b.centre, b.radius + 1.0f)) {
            focus_.brushes.push_back(b);
            focus_.brushes.back().family = family(b.id);
            focus_.brushes.back().debris = physics_.debris(b.id);
        }
    }
    for (const TraceFocus::Prop& p : focus_.all_props) {
        if (meets(p.centre, p.radius)) {
            focus_.props.push_back(p);
            TraceFocus::Prop& near = focus_.props.back();
            near.family = family(p.id);
            near.debris = physics_.debris(p.id);
            const PhysicsProps::Body* b = physics_.body(p.id);
            near.light = b && !b->frozen && b->mass < PhysicsProps::kShoveMass;
        }
    }
    for (const TraceFocus::Npc& n : focus_.all_npcs) {
        if (n.at[0] + n.hull.maxs[0] >= lo[0] && n.at[0] + n.hull.mins[0] <= hi[0] &&
            n.at[1] + n.hull.maxs[1] >= lo[1] && n.at[1] + n.hull.mins[1] <= hi[1] &&
            n.at[2] + n.hull.maxs[2] >= lo[2] && n.at[2] + n.hull.mins[2] <= hi[2]) {
            focus_.npcs.push_back(n);
        }
    }
    focus_.player = false;
    if (player_ && !player_->removed()) {
        const formats::Vec3 at = player_->feet(), mins = player_->mins(), maxs = player_->maxs();
        focus_.player = at[0] + maxs[0] >= lo[0] && at[0] + mins[0] <= hi[0] && at[1] + maxs[1] >= lo[1] &&
                        at[1] + mins[1] <= hi[1] && at[2] + maxs[2] >= lo[2] && at[2] + mins[2] <= hi[2];
    }
    collision_->focus(lo, hi);
    focus_.active = true;
}

namespace {

constexpr float kSolidCell = 256.0f; // The grid's cells, in units a side.
constexpr int kSolidQueryCells = 64; // A sweep across more looks at every one.
constexpr float kSolidSlack = 2.0f;  // Room to spare about each sphere.

} // namespace

void World::file_solid(std::uint32_t index) const {
    SolidGrid& g = solid_grid_;
    SolidGrid::Entry& en = g.entries[index];
    const Entity& e = *entities_[en.id];
    // Where trace puts its sphere and how big (as it computes them there).
    formats::Vec3 centre{};
    float radius = 0;
    if (en.prop) {
        const std::size_t group = solid_props_[index - solid_brushes_.size()].second;
        const std::optional<Transform> moved = render_transform(en.id);
        centre = moved ? moved->apply(e.origin()) : e.origin();
        radius = collision_->group_reach(group) + 1.0f;
    } else {
        const auto& m = bsp_.models[solid_brushes_[index].second];
        Transform pose = Transform::translate(e.origin());
        if (const auto moved = render_transform(en.id)) {
            pose = moved->after(pose);
        }
        centre = pose.apply({(m.mins[0] + m.maxs[0]) * 0.5f, (m.mins[1] + m.maxs[1]) * 0.5f,
                             (m.mins[2] + m.maxs[2]) * 0.5f});
        for (int k = 0; k < 3; ++k) {
            radius += (m.maxs[k] - m.mins[k]) * (m.maxs[k] - m.mins[k]) * 0.25f;
        }
        radius = std::sqrt(radius);
    }
    const float reach = radius + kSolidSlack;
    en.always = e.parent() != kNoEntity || !std::isfinite(centre[0]) || !std::isfinite(centre[1]) ||
                !std::isfinite(reach);
    if (en.always) {
        g.always.push_back(index);
        return;
    }
    const auto cell = [](float v, float origin, int n) {
        const float c = std::floor((v - origin) / kSolidCell);
        return c >= static_cast<float>(n - 1) ? n - 1 : c >= 0.0f ? static_cast<int>(c) : 0;
    };
    en.range = {cell(centre[0] - reach, g.x0, g.nx), cell(centre[1] - reach, g.y0, g.ny),
                cell(centre[0] + reach, g.x0, g.nx), cell(centre[1] + reach, g.y0, g.ny)};
    for (int y = en.range[1]; y <= en.range[3]; ++y) {
        for (int x = en.range[0]; x <= en.range[2]; ++x) {
            g.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(g.nx) + static_cast<std::size_t>(x)]
                .push_back(index);
        }
    }
}

void World::unfile_solid(std::uint32_t index) const {
    SolidGrid& g = solid_grid_;
    const SolidGrid::Entry& en = g.entries[index];
    const auto drop = [&](std::vector<std::uint32_t>& list) {
        list.erase(std::remove(list.begin(), list.end(), index), list.end());
    };
    if (en.always) {
        drop(g.always);
        return;
    }
    for (int y = en.range[1]; y <= en.range[3]; ++y) {
        for (int x = en.range[0]; x <= en.range[2]; ++x) {
            drop(g.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(g.nx) + static_cast<std::size_t>(x)]);
        }
    }
}

void World::file_solids() const {
    SolidGrid& g = solid_grid_;
    if (!g.built) {
        g.built = true;
        g.entries.clear();
        g.cells.clear();
        g.always.clear();
        g.of.clear();
        g.moved.clear();
        g.found.clear();
        g.query = 0;
        g.nx = g.ny = 0;
        if (bsp_.models.empty()) {
            return;
        }
        const formats::BspModel& world = bsp_.models[0];
        const auto count = [](float lo, float hi) {
            const float n = std::ceil((hi - lo) / kSolidCell);
            return n >= 1.0f && n <= 1024.0f ? static_cast<int>(n) : n > 1024.0f ? 1024 : 1;
        };
        g.x0 = world.mins[0];
        g.y0 = world.mins[1];
        g.nx = count(world.mins[0], world.maxs[0]);
        g.ny = count(world.mins[1], world.maxs[1]);
        g.cells.resize(static_cast<std::size_t>(g.nx) * static_cast<std::size_t>(g.ny));
        for (const auto& [id, model] : solid_brushes_) {
            g.entries.push_back({id, false});
        }
        for (const auto& [id, group] : solid_props_) {
            g.entries.push_back({id, true});
        }
        g.seen.assign(g.entries.size(), 0);
        for (std::uint32_t i = 0; i < g.entries.size(); ++i) {
            Entity& e = *entities_[g.entries[i].id];
            e.pose_watch_ = &g.moved;
            e.pose_listed_ = false;
            g.of[e.id()].push_back(i);
            file_solid(i);
        }
        return;
    }
    // Those moved since: filed again.
    for (std::size_t m = 0; m < g.moved.size(); ++m) {
        const EntityId id = g.moved[m];
        entities_[id]->pose_listed_ = false;
        if (const auto it = g.of.find(id); it != g.of.end()) {
            for (const std::uint32_t i : it->second) {
                unfile_solid(i);
                file_solid(i);
            }
        }
    }
    g.moved.clear();
}

const std::vector<std::uint32_t>* World::solids_near(const formats::Vec3& start, const formats::Vec3& end,
                                                     float sweep) const {
    file_solids();
    SolidGrid& g = solid_grid_;
    if (g.nx == 0) {
        return nullptr;
    }
    const float reach = sweep + kSolidSlack;
    const float lo_x = std::min(start[0], end[0]) - reach, hi_x = std::max(start[0], end[0]) + reach;
    const float lo_y = std::min(start[1], end[1]) - reach, hi_y = std::max(start[1], end[1]) + reach;
    if (!std::isfinite(lo_x) || !std::isfinite(hi_x) || !std::isfinite(lo_y) || !std::isfinite(hi_y)) {
        return nullptr;
    }
    const auto cell = [](float v, float origin, int n) {
        const float c = std::floor((v - origin) / kSolidCell);
        return c >= static_cast<float>(n - 1) ? n - 1 : c >= 0.0f ? static_cast<int>(c) : 0;
    };
    const int x0 = cell(lo_x, g.x0, g.nx), x1 = cell(hi_x, g.x0, g.nx);
    const int y0 = cell(lo_y, g.y0, g.ny), y1 = cell(hi_y, g.y0, g.ny);
    if ((x1 - x0 + 1) * (y1 - y0 + 1) > kSolidQueryCells) {
        return nullptr;
    }
    if (++g.query == 0) {
        std::fill(g.seen.begin(), g.seen.end(), 0);
        g.query = 1;
    }
    g.found.clear();
    const auto take = [&](std::uint32_t i) {
        if (g.seen[i] != g.query) {
            g.seen[i] = g.query;
            g.found.push_back(i);
        }
    };
    for (const std::uint32_t i : g.always) {
        take(i);
    }
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            for (const std::uint32_t i :
                 g.cells[static_cast<std::size_t>(y) * static_cast<std::size_t>(g.nx) + static_cast<std::size_t>(x)]) {
                take(i);
            }
        }
    }
    std::sort(g.found.begin(), g.found.end());
    return &g.found;
}

bool World::climbs(const Trace& t) const {
    if (t.fraction >= 1.0f && !t.start_solid) {
        return false;
    }
    if (t.contents & contents::Ladder) {
        return true;
    }
    const Entity* e = t.entity >= 0 ? entity(static_cast<EntityId>(t.entity)) : nullptr;
    const Entity* carrier = e && e->parent() != kNoEntity ? entity(e->parent()) : nullptr;
    return carrier && e->classname() == "func_brush" && carrier->value("climbable") == "1";
}

Trace World::trace(const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& mins,
                   const formats::Vec3& maxs, std::int32_t mask, EntityId ignore, EntityId ignore2) const {
    Trace best = collision_->trace(0, start, end, mins, maxs, mask);
    const EntityId ignored_family = ignore2 != kNoEntity ? family(ignore2) : kNoEntity;
    const bool debris = physics_.any_debris() && !(mask & contents::Debris);
    float sweep = 0;
    for (int k = 0; k < 3; ++k) {
        sweep += (maxs[k] - mins[k]) * (maxs[k] - mins[k]) * 0.25f;
    }
    sweep = std::sqrt(sweep);
    // What one entity's own trace adds: the nearer wins. One the sweep starts
    // inside and leaves (its fraction 1) only marks the start solid: what
    // else stops the sweep still does (until 2026-12-24 it took its place, so
    // a player thrown while overlapping a prop went through walls and floors).
    const auto meets = [&best](const Trace& t, EntityId id) {
        const bool start_solid = best.start_solid || t.start_solid;
        if (t.fraction < best.fraction || (t.start_solid && !best.start_solid && t.fraction <= best.fraction)) {
            best = t;
            best.entity = static_cast<std::int32_t>(id);
        }
        best.start_solid = start_solid;
    };
    // A brush entity's model, posed (its model space to the world: the map
    // pose, then any motion); skipped nowhere near the sweep (a sphere
    // around the model's bounds).
    const auto brush = [&](EntityId id, std::size_t model, const Transform& pose, const formats::Vec3& centre,
                           float radius) {
        const formats::Vec3 d{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
        const formats::Vec3 w{centre[0] - start[0], centre[1] - start[1], centre[2] - start[2]};
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        const float f = dd > 0 ? std::clamp((w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / dd, 0.0f, 1.0f) : 0.0f;
        const float x = w[0] - d[0] * f, y = w[1] - d[1] * f, z = w[2] - d[2] * f;
        const float r = radius + sweep;
        if (x * x + y * y + z * z > r * r) {
            return;
        }
        Trace t = collision_->trace_moved(model, pose, start, end, mins, maxs, mask);
        meets(t, id);
    };
    if (focus_.active) {
        for (const TraceFocus::Brush& b : focus_.brushes) {
            if (b.id != ignore && b.id != ignore2 && (ignored_family == kNoEntity || b.family != ignored_family) &&
                !(debris && b.debris)) {
                brush(b.id, b.model, b.pose, b.centre, b.radius);
            }
        }
    }
    // Unfocused, those filed near the sweep (all of them for a long one).
    const std::vector<std::uint32_t>* near = focus_.active ? nullptr : solids_near(start, end, sweep);
    if (!focus_.active) {
        const auto brush_entity = [&](EntityId id, std::size_t model) {
            const Entity& e = *entities_[id];
            if (id == ignore || id == ignore2 || e.removed() || e.hidden() ||
                (ignored_family != kNoEntity && family(id) == ignored_family) || (debris && physics_.debris(id))) {
                return;
            }
            Transform pose = Transform::translate(e.origin());
            if (const auto moved = render_transform(id)) {
                pose = moved->after(pose);
            }
            const auto& m = bsp_.models[model];
            const formats::Vec3 centre = pose.apply({(m.mins[0] + m.maxs[0]) * 0.5f, (m.mins[1] + m.maxs[1]) * 0.5f,
                                                     (m.mins[2] + m.maxs[2]) * 0.5f});
            float radius = 0;
            for (int k = 0; k < 3; ++k) {
                radius += (m.maxs[k] - m.mins[k]) * (m.maxs[k] - m.mins[k]) * 0.25f;
            }
            brush(id, model, pose, centre, std::sqrt(radius));
        };
        if (near) {
            for (const std::uint32_t i : *near) {
                if (i >= solid_brushes_.size()) {
                    break; // The props follow.
                }
                brush_entity(solid_brushes_[i].first, solid_brushes_[i].second);
            }
        } else {
            for (const auto& [id, model] : solid_brushes_) {
                brush_entity(id, model);
            }
        }
    }
    // An NPC's own sweeps pass through the light props it shoves aside
    // (PhysicsProps::shove_by_npcs; OpenBL's). Not what they shoot: until
    // 2026-12-30 their bullets went through every such prop.
    const bool npc_mover = !(mask & contents::LightProps) && ignore != kNoEntity && ignore < entities_.size() &&
                           npc_solid_class(entities_[ignore]->classname());
    // The player's own moves, through the props they are stuck in.
    const bool player_mover = player_ && ignore == player_->id() && mask == contents::PlayerSolid;
    const auto shoved = [&](EntityId id) {
        const PhysicsProps::Body* b = physics_.body(id);
        return b && !b->frozen && b->mass < PhysicsProps::kShoveMass;
    };
    if ((mask & contents::Solid) && !(mask & contents::SkipProps) && focus_.active) {
        // Focused (a body's corners): the props near, posed already.
        const formats::Vec3 d{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        for (const TraceFocus::Prop& p : focus_.props) {
            if (p.id == ignore || p.id == ignore2 || (ignored_family != kNoEntity && p.family == ignored_family) ||
                (debris && p.debris) || (npc_mover && p.light) || (player_mover && player_->slips(p.id))) {
                continue;
            }
            const formats::Vec3 w{p.centre[0] - start[0], p.centre[1] - start[1], p.centre[2] - start[2]};
            const float f = dd > 0 ? std::clamp((w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / dd, 0.0f, 1.0f) : 0.0f;
            const float x = w[0] - d[0] * f, y = w[1] - d[1] * f, z = w[2] - d[2] * f;
            const float r = p.radius + sweep;
            if (x * x + y * y + z * z > r * r) {
                continue;
            }
            Trace t = collision_->trace_group(p.group, p.pose, start, end, mins, maxs, mask);
            meets(t, p.id);
        }
    } else if ((mask & contents::Solid) && !(mask & contents::SkipProps)) {
        const formats::Vec3 d{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
        const float dd = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        const auto prop_entity = [&](EntityId id, std::size_t group) {
            const Entity& e = *entities_[id];
            if (id == ignore || id == ignore2 || e.removed() || e.hidden()) {
                return;
            }
            // Skip props nowhere near the sweep: a sphere about the prop's
            // origin, which its turning does not move, so its angles are
            // read only for the props near it (a ragdoll traces a thousand
            // times a frame).
            const std::optional<Transform> moved = render_transform(id);
            const formats::Vec3 centre = moved ? moved->apply(e.origin()) : e.origin();
            const float radius = collision_->group_reach(group) + sweep + 1.0f;
            const formats::Vec3 w{centre[0] - start[0], centre[1] - start[1], centre[2] - start[2]};
            const float f = dd > 0 ? std::clamp((w[0] * d[0] + w[1] * d[1] + w[2] * d[2]) / dd, 0.0f, 1.0f) : 0.0f;
            const float x = w[0] - d[0] * f, y = w[1] - d[1] * f, z = w[2] - d[2] * f;
            if (x * x + y * y + z * z > radius * radius) {
                return;
            }
            if ((ignored_family != kNoEntity && family(id) == ignored_family) || (debris && physics_.debris(id)) ||
                (npc_mover && shoved(id)) || (player_mover && player_->slips(id))) {
                return;
            }
            Transform pose = prop_map_pose(id);
            if (moved) {
                pose = moved->after(pose);
            }
            Trace t = collision_->trace_group(group, pose, start, end, mins, maxs, mask);
            meets(t, id);
        };
        if (near) {
            for (const std::uint32_t i : *near) {
                if (i >= solid_brushes_.size()) {
                    const auto& [id, group] = solid_props_[i - solid_brushes_.size()];
                    prop_entity(id, group);
                }
            }
        } else {
            for (const auto& [id, group] : solid_props_) {
                prop_entity(id, group);
            }
        }
    }
    if (mask & contents::Monster) {
        trace_npcs(start, end, mins, maxs, ignore, ignore2, best);
    }
    return best;
}

namespace {

// The box [mins, maxs] swept from start to end against the box [bmins,
// bmaxs] at `at` (slabs: the start point against that box grown by the
// moving one), onto `best` if nearer. Starting inside it lets the box out.
void sweep_box(const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& mins,
               const formats::Vec3& maxs, const formats::Vec3& at, const formats::Vec3& bmins,
               const formats::Vec3& bmaxs, EntityId id, Trace& best) {
    const formats::Vec3 d{end[0] - start[0], end[1] - start[1], end[2] - start[2]};
    float enter = -1.0f, leave = 1.0f;
    formats::Vec3 normal{};
    bool inside = true, missed = false;
    for (std::size_t k = 0; k < 3 && !missed; ++k) {
        const float lo = at[k] + bmins[k] - maxs[k], hi = at[k] + bmaxs[k] - mins[k];
        const float s = start[k];
        inside = inside && s > lo && s < hi;
        if (std::abs(d[k]) < 1e-6f) {
            missed = s <= lo || s >= hi;
            continue;
        }
        float t0 = (lo - s) / d[k], t1 = (hi - s) / d[k];
        float n = -1.0f;
        if (t0 > t1) {
            std::swap(t0, t1);
            n = 1.0f;
        }
        if (t0 > enter) {
            enter = t0;
            normal = {};
            normal[k] = n;
        }
        leave = std::min(leave, t1);
        missed = enter > leave;
    }
    if (missed || inside || enter < 0.0f || enter >= best.fraction) {
        return;
    }
    // Stopped a hair short, as brushes stop it.
    const float length = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    const float f = std::max(0.0f, enter - 0.03125f / std::max(1e-3f, length));
    best.fraction = f;
    best.end = {start[0] + d[0] * f, start[1] + d[1] * f, start[2] + d[2] * f};
    best.normal = normal;
    best.contents = contents::Monster;
    best.entity = static_cast<std::int32_t>(id);
}

} // namespace

void World::trace_npcs(const formats::Vec3& start, const formats::Vec3& end, const formats::Vec3& mins,
                       const formats::Vec3& maxs, EntityId ignore, EntityId ignore2, Trace& best) const {
    if (focus_.active) {
        for (const TraceFocus::Npc& n : focus_.npcs) {
            if (n.id != ignore && n.id != ignore2) {
                sweep_box(start, end, mins, maxs, n.at, n.hull.mins, n.hull.maxs, n.id, best);
            }
        }
    } else {
        for (const EntityId id : npc_solids()) {
            const Entity& e = *entities_[id];
            if (id == ignore || id == ignore2 || e.removed() || e.hidden() ||
                (e.parent() != kNoEntity && rides_player(id))) { // (OpenBL's: what rides the player is in nobody's way.)
                continue;
            }
            // The dead stop nothing: asked only of one in the way (its
            // health is stats looked up by name, and nearly every sweep
            // passes nearly every NPC by).
            // By its own hull (Source's collision box): a runner's 24 units,
            // not a man's 72.
            Trace hit = best;
            const NpcHull hull = npc_hull(e);
            sweep_box(start, end, mins, maxs, e.position(), hull.mins, hull.maxs, id, hit);
            if (!(hit.fraction < best.fraction)) {
                continue;
            }
            if (const auto c = npc_characters_.find(id); c != npc_characters_.end() && dead(c->second)) {
                continue;
            }
            best = hit;
        }
    }
    // The player stands in NPCs' way too (their sweeps: the player's own
    // ignore it).
    if (player_ && player_->id() != ignore && player_->id() != ignore2 && !player_->removed()) {
        sweep_box(start, end, mins, maxs, player_->feet(), player_->mins(), player_->maxs(), player_->id(), best);
    }
}

namespace {

constexpr std::array<std::uint32_t, 3> kBoxTriangles[] = {{0, 1, 3}, {0, 3, 2}, {4, 6, 7}, {4, 7, 5},
                                                          {0, 4, 5}, {0, 5, 1}, {2, 3, 7}, {2, 7, 6},
                                                          {0, 2, 6}, {0, 6, 4}, {1, 5, 7}, {1, 7, 3}};

// A prop entity made SOLID_VPHYSICS ("solid" 6) whose model has no .phy is
// hit by nothing in the original: the engine's ClipRayToCollideable
// (engine.dll 0x20069730) tries its VPhysics model (0x20069390, none: no
// hit) and falls back to a box only for SOLID_OBB, and it has no physics
// object either. So it is not given the model's box, as a static prop is
// (CStaticProp, 0x200e8234: "SOLID_VPHYSICS static prop with no vphysics
// model!", made SOLID_BBOX). Character models' hulls can be far off: the
// tutorial's wolves (Wolf_Form.mdl, 670 units across) would wall off the
// alley the Sabbat charge down.
bool solid_vphysics(const Entity& e) { return e.value("solid") == "6"; }

// SOLID_BSP on a model that is no brush: hit by nothing either. The same
// ClipRayToCollideable asks the brush (0x20069500) only for a brush model,
// the box (0x20069570) only for solid 2 and the physics model only for 6.
// The Unofficial Patch's two telescope doors in sp_observatory_2, whose box
// would wall off the top of the stairs (the original's are solid 0).
bool solid_bsp(const Entity& e) {
    return e.value("solid") == "1" && std::string_view(e.classname()).starts_with("prop_dynamic");
}

// The props that stop nothing that walks: prop_sign, prop_button and
// prop_radio, a prop_switch without spawnflag 32768 and a prop_model_state
// without spawnflag 4. Their Spawn (CPropSign's 0x10211b40, CPropButton's
// 0x10215750, CPropRadio's 0x1022c220, CPropSwitch's 0x1020d850,
// CPropModelState's 0x10216610) puts each in collision group 1, Source's
// COLLISION_GROUP_DEBRIS, and the game rules' ShouldCollide (0x1042df70,
// asked for every entity a trace meets, CTraceFilterSimple::ShouldHitEntity
// 0x101d31c0) lets no group but 0 meet that one: the player moves with
// group 6 (taken as 3, 0x1042c0c0) and an NPC with 7 (0x1027c646), a shot
// or the use search with 0. So a walker goes through a bus stop's sign and
// over a newspaper on a bench, and a shot is stopped by them
// (contents::Debris). (The shape a shot meets is OpenBL's, the model's
// collision model where it has one: the original's is the model's hull
// turned with it, SOLID_OBB.)
bool debris_prop(const Entity& e) {
    const std::string_view cls = e.classname();
    if (cls == "prop_sign" || cls == "prop_button" || cls == "prop_radio") {
        return true;
    }
    if (cls == "prop_switch") {
        return (e.spawnflags() & 0x8000) == 0;
    }
    return cls == "prop_model_state" && (e.spawnflags() & 4) == 0;
}

PropShape read_prop_shape(const vfs::GameFileSystem& files, const std::string& path, bool vphysics) {
    PropShape shape;
    shape.loaded = true;
    try {
        if (vphysics) {
            std::string phy = path;
            if (phy.size() > 4) {
                phy.replace(phy.size() - 4, 4, ".phy");
            }
            if (const auto data = files.read(phy)) {
                for (auto& s : formats::parse_phy(*data).solids) {
                    for (auto& piece : s.pieces) {
                        shape.pieces.push_back(std::move(piece));
                    }
                }
            }
        }
        if (shape.pieces.empty()) {
            if (const auto file = files.model(path)) {
                const formats::MdlFile& mdl = *file;
                if (mdl.hull_max[0] > mdl.hull_min[0]) {
                    shape.box = std::pair{formats::Vec3{mdl.hull_min[0], mdl.hull_min[1], mdl.hull_min[2]},
                                          formats::Vec3{mdl.hull_max[0], mdl.hull_max[1], mdl.hull_max[2]}};
                }
            }
        }
    } catch (const formats::FormatError&) {
    }
    return shape;
}

// A shape's pieces placed by `pose`, each handed to `add`.
template <class Add>
void emit_prop_shape(const PropShape& shape, const Transform& pose, Add&& add) {
    std::vector<formats::Vec3> points;
    for (const formats::PhyConvex& piece : shape.pieces) {
        points.clear();
        for (const auto& v : piece.vertices) {
            points.push_back(pose.apply(v));
        }
        add(points, std::span<const std::array<std::uint32_t, 3>>(piece.triangles));
    }
    if (shape.pieces.empty() && shape.box) {
        // The model's box: its eight corners, as twelve triangles.
        const auto& [lo, hi] = *shape.box;
        for (int c = 0; c < 8; ++c) {
            points.push_back(pose.apply({c & 1 ? hi[0] : lo[0], c & 2 ? hi[1] : lo[1], c & 4 ? hi[2] : lo[2]}));
        }
        add(points, std::span<const std::array<std::uint32_t, 3>>(kBoxTriangles));
    }
}

} // namespace

std::size_t World::load_prop_collision(const vfs::GameFileSystem& files) {
    // The bodies read their materials from the files (surfaceproperties.txt):
    // given none yet, these are the world's.
    if (!files_) {
        set_files(&files);
    }
    using Shape = PropShape;
    std::map<std::string, Shape> shapes;
    auto shape_of = [&](const std::string& path, bool vphysics) -> const Shape& {
        Shape& shape = shapes[path + (vphysics ? "#6" : "#2")];
        if (!shape.loaded) {
            shape = read_prop_shape(files, path, vphysics);
        }
        return shape;
    };
    auto emit = [](const Shape& shape, const Transform& pose, auto&& add) { emit_prop_shape(shape, pose, add); };
    std::size_t solid = 0;
    for (const formats::BspStaticProp& prop : bsp_.static_props) {
        if (prop.solid == 0 || prop.model >= bsp_.static_prop_models.size()) {
            continue;
        }
        const Shape& shape =
            shape_of(formats::normalize_game_path(bsp_.static_prop_models[prop.model]), prop.solid == 6);
        if (shape.pieces.empty() && !shape.box) {
            continue;
        }
        // Flag 0x10, STATIC_PROP_NO_SHADOW: no shade on the light at a point.
        const bool shadow = (prop.flags & 0x10) == 0;
        // Solid as a box: its lump says so (2), or says SOLID_VPHYSICS (6)
        // of a model with no collision model, which the original makes
        // SOLID_BBOX (CStaticProp, engine.dll 0x200e8234). The graph's
        // builder passes through these (contents::SkipBoxProps).
        const bool box = shape.pieces.empty();
        emit(shape, angle_pose(prop.origin, prop.angles), [&](const auto& points, const auto& triangles) {
            collision_->add_hull(points, triangles, shadow, box);
        });
        ++solid;
    }
    // Prop entities: in their own space, posed when traced.
    solid_props_.clear();
    prop_groups_.clear();
    lay_out_solids();
    for (EntityId id = 0; id < entities_.size(); ++id) {
        const Entity& e = *entities_[id];
        const std::string_view cls = e.classname();
        const std::string model = formats::normalize_game_path(e.value("model"));
        // Not door knobs, nor ornaments (prop_dynamic_ornament: worn or held
        // by the entity they are attached to, as Romero his shotgun).
        // (Nor the maps' ragdolls: their bodies are the client's, game::Ragdoll.)
        // Containers too, by their .phy whatever their "solid" says
        // (CItemContainer::Spawn, 0x10209350: SOLID_VPHYSICS). And the
        // security cameras, breakable props (docs/scripting/cameras.md).
        const bool container = cls.starts_with("item_container") && cls != "item_container_lock";
        const bool prop = cls.starts_with("prop_") || cls == "security_camera";
        if (!model.ends_with(".mdl") || (!container && (!prop || cls.starts_with("prop_doorknob") ||
                                                        cls.starts_with("prop_dynamic_ornament") ||
                                                        cls == "prop_ragdoll" || e.value("solid") == "0" ||
                                                        solid_bsp(e)))) {
            continue;
        }
        // Solid 2: its box; otherwise (6, VPhysics, and prop_physics) its .phy.
        const Shape& shape = shape_of(model, container || e.value("solid") != "2");
        if (shape.pieces.empty() && (!shape.box || solid_vphysics(e))) {
            continue;
        }
        const std::size_t group = collision_->add_group();
        emit(shape, Transform{}, [&](const auto& points, const auto& triangles) {
            collision_->add_group_hull(group, points, triangles);
        });
        if (!collision_->group_empty(group)) {
            solid_props_.emplace_back(id, group);
            prop_groups_[id] = group;
            lay_out_solids();
            ++solid;
        }
    }
    // The physics props' bodies (docs/scripting/physics.md). Those a
    // constraint not built holds stay as the map has them (none of the
    // maps' now: the ball sockets, welds and hinges hold theirs,
    // docs/scripting/physics.md#constraints).
    std::set<std::string, std::less<>> held;
    for (const auto& e : entities_) {
        const std::string& cls = e->classname();
        if (cls.starts_with("phys_") && cls != "phys_ballsocket" && cls != "phys_constraint" && cls != "phys_hinge" &&
            cls != "phys_thruster" && cls != "phys_convert") {
            for (const char* key : {"attach1", "attach2"}) {
                if (const std::string_view name = e->value(key); !name.empty()) {
                    held.insert(lower(name));
                }
            }
        }
    }
    physics_.clear();
    brush_bodies_.clear();
    converted_.clear();
    for (const auto& [id, group] : solid_props_) {
        if (debris_prop(*entities_[id])) {
            physics_.set_debris_entity(id, true);
        }
    }
    begin_trace_focus(); // (Nothing moves while the bodies are made.)
    for (const auto& [id, group] : solid_props_) {
        const Entity& e = *entities_[id];
        if (e.classname() == "prop_physics") {
            if (const auto shape = PhysicsShape::load(files, e.value("model"))) {
                physics_.add(*this, id, *shape, held.count(lower(e.targetname())) != 0);
            }
        } else if (e.classname() == "prop_haunted" || e.classname() == "prop_physics_contested") {
            // Held still until flung (CPropHaunted's Spawn, 0x10213ae0:
            // VPhysicsInitNormal, then EnableMotion(false)), or pulled free
            // (CPhysicsPropContested's, 0x10192ab0).
            if (const auto shape = PhysicsShape::load(files, e.value("model"))) {
                physics_.add(*this, id, *shape);
                physics_.set_frozen(id, true);
            }
        }
    }
    // func_physbox and func_pushable: brush entities with bodies, from the
    // map's own collision for their brush models.
    for (EntityId id = 0; id < entities_.size(); ++id) {
        const Entity& e = *entities_[id];
        const std::string_view model = e.value("model");
        if ((e.classname() != "func_physbox" && e.classname() != "func_pushable") || model.size() < 2 || model[0] != '*') {
            continue;
        }
        const auto index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (const auto shape = PhysicsShape::from_brush(bsp_, index)) {
            physics_.add(*this, id, *shape, held.count(lower(e.targetname())) != 0);
            brush_bodies_[id] = index;
        }
    }
    end_trace_focus();
    physics_.pair_overlaps(*this);
    touch();
    return solid;
}

bool World::add_prop_collision(EntityId id) {
    const Entity* e = entity(id);
    if (!e || !files_ || prop_groups_.count(id) || solid_bsp(*e)) {
        return false;
    }
    const bool item = item_body(*e);
    const std::string model = formats::normalize_game_path(item ? drawn_model(*e, rules_) : std::string(e->value("model")));
    const bool vphysics = item || e->value("solid") != "2";
    PropShape& shape = prop_shapes_[model + (vphysics ? "#6" : "#2")];
    if (!shape.loaded) {
        shape = read_prop_shape(*files_, model, vphysics);
    }
    if (shape.pieces.empty() && (!shape.box || item || solid_vphysics(*e))) {
        return false;
    }
    const std::size_t group = collision_->add_group();
    emit_prop_shape(shape, Transform{}, [&](const auto& points, const auto& triangles) {
        collision_->add_group_hull(group, points, triangles);
    });
    if (collision_->group_empty(group)) {
        return false;
    }
    solid_props_.emplace_back(id, group);
    prop_groups_[id] = group;
    lay_out_solids();
    if (debris_prop(*e)) {
        physics_.set_debris_entity(id, true);
    }
    if (e->classname() == "prop_physics") {
        if (const PhysicsShape* body = physics_shape(e->value("model"))) {
            physics_.add(*this, id, *body);
        }
    } else if (item) {
        if (const PhysicsShape* body = physics_shape(model)) {
            physics_.add(*this, id, *body);
            physics_.set_debris(id, true);
        }
    }
    touch();
    return true;
}

bool World::reshape_prop_collision(EntityId id) {
    const auto it = prop_groups_.find(id);
    if (it == prop_groups_.end()) {
        return add_prop_collision(id);
    }
    const Entity* e = entity(id);
    if (!e || !files_) {
        return false;
    }
    collision_->clear_group(it->second);
    const std::string model = formats::normalize_game_path(e->value("model"));
    const bool vphysics = e->value("solid") != "2";
    PropShape& shape = prop_shapes_[model + (vphysics ? "#6" : "#2")];
    if (!shape.loaded) {
        shape = read_prop_shape(*files_, model, vphysics);
    }
    if (!shape.pieces.empty() || (shape.box && !solid_vphysics(*e))) {
        emit_prop_shape(shape, Transform{}, [&](const auto& points, const auto& triangles) {
            collision_->add_group_hull(it->second, points, triangles);
        });
    }
    lay_out_solids();
    touch();
    return !collision_->group_empty(it->second);
}

const PhysicsShape* World::physics_shape(std::string_view model) {
    if (!files_) {
        return nullptr;
    }
    auto it = physics_shapes_.find(model);
    if (it == physics_shapes_.end()) {
        it = physics_shapes_.emplace(std::string(model), PhysicsShape::load(*files_, model)).first;
    }
    return it->second ? &*it->second : nullptr;
}

bool World::damage(EntityId id, const Entity::Damage& damage) {
    Entity* e = entity(id);
    if (!e || e->removed()) {
        return false;
    }
    if (damage.line && damage.trace_push > 0) {
        // CBaseEntity::TraceAttack (0x100a7de0): before AddMultiDamage, the
        // physics object takes ApplyForceOffset (vt +0x7c) of the shot's
        // direction x GetDmg x 10 at the trace's end (0x100a7ed3). Every
        // prop class keeps that TraceAttack (CBreakable's ends in it).
        const auto& [a, b] = *damage.line;
        const formats::Vec3 d{b[0] - a[0], b[1] - a[1], b[2] - a[2]};
        const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (len > 1e-3f) {
            const float f = damage.trace_push * 10.0f / len;
            physics_.push(id, b, {d[0] * f, d[1] * f, d[2] * f});
        }
    }
    if (converted(id)) {
        // A simple physics object: CBaseEntity::OnTakeDamage's push alone.
        physics_.push_by_damage(*this, id, damage.points, damage.bits, damage.from, damage.attacker);
        return true;
    }
    return e->take_damage(*this, damage);
}

bool World::explode(std::string_view params, const formats::Vec3& origin, EntityId inflictor) {
    // The first params_explosion of that name (FindEntityByName and a cast
    // to CParamsExplosion, 0x10104650).
    const Entity* p = nullptr;
    for (const EntityId id : find_by_name(params)) {
        if (entities_[id]->classname() == "params_explosion") {
            p = entities_[id].get();
            break;
        }
    }
    if (!p) {
        return false; // "%s could not find explosion parameters: %s"
    }
    // The explosion (0x10104730): what its spawnflags pick.
    const int flags = p->spawnflags();
    const auto number = [&](std::string_view key) { return p->number(key); };
    ExplosionEffect fx;
    fx.origin = origin;
    if ((flags & 1) && number("dl_radius") > 1.0f) {
        fx.light = true;
        std::sscanf(std::string(p->value("dl_color")).c_str(), "%d %d %d", &fx.r, &fx.g, &fx.b);
        fx.radius = number("dl_radius");
        fx.seconds = number("dl_time");
        fx.decay = number("dl_decay");
        fx.exponent = static_cast<int>(number("dl_exponent"));
    }
    if (flags & 4) {
        fx.particle = std::string(p->value("particle"));
    }
    if (fx.light || !fx.particle.empty()) {
        request_explosion_effect(fx);
    }
    // Damage (flag 2): a blast (and a burn's with flag 64) of dmg_amount
    // dice over dmg_radius, of what damage_players, damage_npcs and
    // damage_breakables let it hurt, through walls with flag 512.
    const float amount = number("dmg_amount"), radius = number("dmg_radius");
    if ((flags & 2) && amount > 0 && radius > 0) {
        Blast blast;
        blast.origin = origin;
        blast.radius = radius;
        blast.dice = amount;
        blast.kind = DamageKind::Lethal;
        blast.bits = damage_bits::Blast | ((flags & 64) ? damage_bits::Burn : 0);
        blast.inflictor = inflictor;
        blast.attacker = inflictor;
        blast.players = p->value("damage_players") != "0";
        blast.npcs = p->value("damage_npcs") != "0";
        blast.breakables = p->value("damage_breakables") != "0";
        blast.through_walls = (flags & 512) != 0;
        radius_damage(blast);
    }
    if (flags & 8) {
        Shake s;
        s.origin = origin;
        s.amplitude = number("shk_amp");
        s.frequency = number("shk_freq");
        s.duration = number("shk_dur");
        s.radius = number("shk_radius");
        s.in_air = number("shk_inair") != 0;
        request_shake(s);
    }
    if ((flags & 32) && number("snd_dist") > 1.0f && !p->value("snd_name").empty()) {
        // Its sound, heard to snd_dist, at a pitch between snd_pitch_min and
        // snd_pitch_max (percent; 100 each unless given).
        const int lo = p->value("snd_pitch_min").empty() ? 100 : static_cast<int>(number("snd_pitch_min"));
        const int hi = p->value("snd_pitch_max").empty() ? 100 : static_cast<int>(number("snd_pitch_max"));
        Sound s;
        s.path = std::string(p->value("snd_name"));
        s.origin = origin;
        s.soundlevel = soundlevel_for_radius(number("snd_dist"));
        s.pitch = static_cast<float>(std::uniform_int_distribution<int>(std::min(lo, hi), std::max(lo, hi))(sound_rng_)) / 100.0f;
        start_sound(std::move(s));
    }
    return true;
}

namespace {

// CAI_BaseNPC::BodyTarget (0x102789c0), noisy: from a quarter of the way
// down from its middle to its origin up to its eyes, by two draws of 0 to
// 0.5 (a bell curve). `lo` and `hi` are its hull's box where it stands.
formats::Vec3 npc_body_target(const formats::Vec3& at, const formats::Vec3& lo, const formats::Vec3& hi,
                              const formats::Vec3& eye, std::mt19937& rng) {
    const auto uniform = [&](float a, float b) { return std::uniform_real_distribution<float>(a, b)(rng); };
    const formats::Vec3 middle{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
    const float r = uniform(0.0f, 0.5f) + uniform(0.0f, 0.5f);
    formats::Vec3 target{};
    for (int k = 0; k < 3; ++k) {
        const float low = middle[k] - (middle[k] - at[k]) * 0.25f;
        target[k] = low + (eye[k] - low) * r;
    }
    return target;
}

} // namespace

std::optional<World::PhysBlastTarget> World::phys_blast_target(EntityId id) {
    Entity* e = entity(id);
    if (!e || e->removed()) {
        return std::nullopt;
    }
    PhysBlastTarget out;
    if (npc_solid_class(e->classname())) {
        // Its shadow hull (CAI_BaseNPC's VPhysicsInitShadow, 0x10272f40);
        // the dead take no damage.
        const Character* c = character(id);
        if (!c || dead(*c)) {
            return std::nullopt;
        }
        const NpcHull hull = npc_hull(*e);
        const formats::Vec3 at = e->position();
        for (int k = 0; k < 3; ++k) {
            out.lo[k] = at[k] + hull.mins[k];
            out.hi[k] = at[k] + hull.maxs[k];
        }
        out.target = npc_body_target(at, out.lo, out.hi, npc_eye(*this, *e), sound_rng_);
        out.npc = true;
        return out;
    }
    if (const PhysicsProps::Body* b = physics_.body(id)) {
        // Its collision points' box.
        out.lo = {1e30f, 1e30f, 1e30f};
        out.hi = {-1e30f, -1e30f, -1e30f};
        for (std::size_t i = 0; i < b->points.size(); ++i) {
            const formats::Vec3 c = PhysicsProps::corner(*b, i);
            for (int k = 0; k < 3; ++k) {
                out.lo[k] = std::min(out.lo[k], c[k]);
                out.hi[k] = std::max(out.hi[k], c[k]);
            }
        }
    } else {
        // A solid prop (CDynamicProp::CreateVPhysics: a static object unless
        // SOLID_NONE), or a func_breakable or func_breakable_surf (always).
        const std::string_view cls = e->classname();
        const bool prop = cls.starts_with("prop_dynamic") && prop_groups_.count(id) != 0;
        const bool brush = cls == "func_breakable" || cls == "func_breakable_surf";
        if (!prop && !brush) {
            return std::nullopt;
        }
        const auto box = prop_box(id);
        if (!box) {
            return std::nullopt;
        }
        out.lo = box->first;
        out.hi = box->second;
    }
    // CBaseEntity::BodyTarget (0x1009f2c0): its middle (WorldSpaceCenter).
    for (int k = 0; k < 3; ++k) {
        out.target[k] = (out.lo[k] + out.hi[k]) * 0.5f;
    }
    return out;
}

std::optional<int> World::radius_damage(const Blast& blast, bool hurt_player) {
    // CSingleplayRules::RadiusDamage (0x10128850): for each thing whose
    // bounds meet the sphere (CEntitySphereQuery) that takes damage and is
    // solid. A blast in water (the point's contents, MASK_WATER) skips the
    // dry (water level 0); one out of it, those under water (level 3).
    // Each one's body target (BodyTarget, vt+0x314, noisy) must be reached
    // by a line through the world alone (CTraceFilterWorldOnly, mask 1),
    // unless through walls; a line begun inside the world counts no
    // distance. The dice less the distance to that target times the dice
    // over the radius (0x10128b43), at least 1, truncated (0x10431320),
    // land as the blast's TraceAttack, the bits unchanged.
    const formats::Vec3& origin = blast.origin;
    const float radius = blast.radius;
    if (radius <= 0) {
        return std::nullopt;
    }
    const float falloff = blast.dice / radius;
    const auto in_water = [&](const formats::Vec3& at) {
        return trace(at, at, {0, 0, 0}, {0, 0, 0}, contents::Water).start_solid;
    };
    const bool wet = in_water(origin);
    const auto meets = [&](const formats::Vec3& lo, const formats::Vec3& hi) {
        float d = 0;
        for (int k = 0; k < 3; ++k) {
            const float c = std::clamp(origin[k], lo[k], hi[k]) - origin[k];
            d += c * c;
        }
        return d <= radius * radius;
    };
    // *OpenBL's:* an NPC's and a prop's water level by the player's rule
    // (Player::check_water): an inch above its bottom, its middle, its eyes.
    const auto water_level = [&](const formats::Vec3& lo, const formats::Vec3& hi, const formats::Vec3& eye) {
        const formats::Vec3 middle{(lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f};
        if (!in_water({middle[0], middle[1], lo[2] + 1.0f})) {
            return 0;
        }
        if (!in_water(middle)) {
            return 1;
        }
        return in_water(eye) ? 3 : 2;
    };
    const auto dice_at = [&](const formats::Vec3& target, int level) -> std::optional<int> {
        if (wet ? level == 0 : level == 3) {
            return std::nullopt;
        }
        float d = 0;
        for (int k = 0; k < 3; ++k) {
            d += (target[k] - origin[k]) * (target[k] - origin[k]);
        }
        d = std::sqrt(d);
        if (!blast.through_walls) {
            const Trace t = collision_->trace(0, origin, target, {0, 0, 0}, {0, 0, 0},
                                              contents::Solid | contents::SkipProps);
            if (t.fraction < 1.0f) {
                return std::nullopt;
            }
            if (t.start_solid) {
                d = 0;
            }
        }
        return static_cast<int>(std::max(blast.dice - d * falloff, 1.0f));
    };
    const auto uniform = [&](float lo, float hi) { return std::uniform_real_distribution<float>(lo, hi)(sound_rng_); };
    std::optional<int> taken_by_player;
    EntityId shield = kNoEntity;
    if (player_ && blast.players && !player_->dead()) {
        const formats::Vec3 feet = player_->feet();
        const formats::Vec3 lo{feet[0] + player_->mins()[0], feet[1] + player_->mins()[1], feet[2] + player_->mins()[2]};
        const formats::Vec3 hi{feet[0] + player_->maxs()[0], feet[1] + player_->maxs()[1], feet[2] + player_->maxs()[2]};
        if (meets(lo, hi)) {
            // CBasePlayer::BodyTarget (0x10174e60), noisy: the feet raised
            // by the view's height times 0.5 to 1.
            const float view = player_->eye()[2] - feet[2];
            taken_by_player = dice_at({feet[0], feet[1], feet[2] + view * uniform(0.5f, 1.0f)}, player_->water_level());
            // Half of it, a shield held up between them (OpenBL's:
            // docs/scripting/loose_things.md#shields).
            if (taken_by_player && physics_.shield(*this) != PhysicsProps::Shield::None &&
                physics_.shield_faces(*this, origin)) {
                shield = physics_.carried()->body;
                physics_.wear_shield(*this, static_cast<float>(*taken_by_player), origin);
                taken_by_player = (*taken_by_player + 1) / 2;
            }
            if (taken_by_player) {
                flinch(player_->id(), {feet[0] - origin[0], feet[1] - origin[1], feet[2] - origin[2]});
            }
            if (taken_by_player && hurt_player) {
                player_->hurt(*this, DiceDamage{blast.kind, *taken_by_player, blast.bits}, blast.attacker);
            }
        }
    }
    for (EntityId id = 0; id < entities_.size(); ++id) {
        Entity& e = *entities_[id];
        if (e.removed() || e.hidden() || id == blast.inflictor || id == shield) {
            continue;
        }
        if (npc_solid_class(e.classname())) {
            Character* c = character(id);
            if (!blast.npcs || !c || dead(*c)) {
                continue;
            }
            const NpcHull hull = npc_hull(e);
            const formats::Vec3 at = e.position();
            const formats::Vec3 lo{at[0] + hull.mins[0], at[1] + hull.mins[1], at[2] + hull.mins[2]};
            const formats::Vec3 hi{at[0] + hull.maxs[0], at[1] + hull.maxs[1], at[2] + hull.maxs[2]};
            if (!meets(lo, hi)) {
                continue;
            }
            const formats::Vec3 eye = npc_eye(*this, e);
            const formats::Vec3 target = npc_body_target(at, lo, hi, eye, sound_rng_);
            if (const auto dice = dice_at(target, water_level(lo, hi, eye))) {
                const int taken = roll_damage(*c, DiceDamage{blast.kind, *dice, blast.bits}, sound_rng_);
                // Any damage a point_explosion does a Hengeyokai freezes
                // him (OnTakeDamage, 0x103801d0; docs/scripting/zygaena.md#frozen).
                const Entity* cause = entity(blast.inflictor);
                if (auto* npc = dynamic_cast<Npc*>(&e); npc && cause && hengeyokai_class(e.classname()) &&
                    cause->classname() == "point_explosion") {
                    npc->freeze();
                }
                // (Dice, struck where it went off: RadiusDamage's damage
                // position. Its TraceAttack makes them flinch.)
                flinch(id, {at[0] - origin[0], at[1] - origin[1], at[2] - origin[2]}, blast.bits,
                       static_cast<float>(taken));
                hurt_npc(id, static_cast<float>(taken), blast.bits, blast.attacker,
                         {false, std::nullopt, origin, false, static_cast<float>(*dice)});
            }
            continue;
        }
        if (!blast.breakables) {
            continue;
        }
        // The rest that breaks: a physics body by its points' bounds; a
        // container with health (its flag 0x20000000) by the box about its
        // shape. CBaseEntity::BodyTarget (0x1009f2c0): its middle
        // (WorldSpaceCenter).
        std::optional<std::pair<formats::Vec3, formats::Vec3>> box;
        if (const PhysicsProps::Body* b = physics_.body(id)) {
            formats::Vec3 lo{1e30f, 1e30f, 1e30f}, hi{-1e30f, -1e30f, -1e30f};
            for (std::size_t i = 0; i < b->points.size(); ++i) {
                const formats::Vec3 corner = PhysicsProps::corner(*b, i);
                for (int k = 0; k < 3; ++k) {
                    lo[k] = std::min(lo[k], corner[k]);
                    hi[k] = std::max(hi[k], corner[k]);
                }
            }
            box = std::pair{lo, hi};
        } else if (e.breakable()) {
            box = prop_box(id);
        }
        if (!box || !meets(box->first, box->second)) {
            continue;
        }
        const formats::Vec3 middle{(box->first[0] + box->second[0]) * 0.5f, (box->first[1] + box->second[1]) * 0.5f,
                                   (box->first[2] + box->second[2]) * 0.5f};
        if (const auto dice = dice_at(middle, water_level(box->first, box->second, middle))) {
            damage(id, {static_cast<float>(*dice), blast.bits, origin, blast.attacker});
        }
    }
    return taken_by_player;
}

bool World::convert_to_physics(EntityId id, bool debris, bool restoring) {
    Entity* e = entity(id);
    if (!e || e->removed() || physics_.has(id) || !files_) {
        return false;
    }
    const std::string_view model = e->value("model");
    std::optional<PhysicsShape> shape;
    std::size_t index = 0;
    if (model.size() > 1 && model[0] == '*') {
        index = static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10));
        if (index == 0 || index >= bsp_.models.size()) {
            return false;
        }
        shape = PhysicsShape::from_brush(bsp_, index);
    } else {
        if (const PhysicsShape* loaded = physics_shape(model)) {
            shape = *loaded;
        }
        if (shape && !prop_groups_.count(id)) {
            add_prop_collision(id); // A prop that was not solid (it adds no body: not a prop_physics).
        }
    }
    if (!shape) {
        return false;
    }
    // Off its parent (the original unlinks it), where it is now.
    const std::optional<Transform> now = render_transform(id);
    e->parent_ = kNoEntity;
    e->tied_.reset();
    if (e->rest_) {
        // The turn the map gave it goes into its motion, which the body's
        // place makes whole; what rides it stays where it is on it.
        const Transform back = inverse(*e->rest_);
        for (const auto& child : entities_) {
            if (child->parent() == id) {
                child->tied_ = child->tied_ ? back.after(*child->tied_) : back;
            }
        }
        e->rest_.reset();
    }
    lay_out_solids();
    if (!restoring) {
        e->set_motion(*this, now);
    }
    // Solid whatever it was (a func_brush never solid becomes so).
    if (index != 0 && std::none_of(solid_brushes_.begin(), solid_brushes_.end(),
                                   [&](const auto& b) { return b.first == id; })) {
        solid_brushes_.emplace_back(id, index);
        lay_out_solids();
    }
    if (index != 0) {
        brush_bodies_[id] = index;
    }
    physics_.add(*this, id, *shape);
    physics_.set_debris(id, debris);
    if (!restoring) {
        physics_.wake(id);
    }
    converted_[id] = debris;
    e->next_think_.reset(); // A door stops swinging.
    touch();
    return true;
}

std::shared_ptr<const World::ModelFile> World::model_file(const std::string& path) const {
    if (const auto it = model_files_.find(path); it != model_files_.end()) {
        return it->second;
    }
    std::shared_ptr<ModelFile> file;
    const auto parsed = files_ && path.ends_with(".mdl") ? files_->model(path) : nullptr;
    if (parsed) {
        try {
            const formats::MdlFile& mdl = *parsed;
            file = std::make_shared<ModelFile>();
            for (const formats::MdlSequence& s : mdl.sequences) {
                ModelSequence out;
                if (s.animation >= 0 && static_cast<std::size_t>(s.animation) < mdl.animations.size()) {
                    const auto& a = mdl.animations[static_cast<std::size_t>(s.animation)];
                    out.seconds = a.frame_count > 1 && a.fps > 0 ? static_cast<float>(a.frame_count - 1) / a.fps : 0.0f;
                }
                out.loops = (s.flags & 1) != 0; // STUDIO_LOOPING.
                file->sequences.emplace_back(lower(s.label), out);
            }
            for (const std::string& include : mdl.include_models) {
                file->includes.push_back(formats::normalize_game_path(include));
            }
            for (int k = 0; k < 3; ++k) {
                file->hull_min[k] = mdl.hull_min[k];
                file->hull_max[k] = mdl.hull_max[k];
                file->eye[k] = mdl.eye_position[k];
            }
            // Attachments where the model rests: its bones as its first
            // sequence's first frame has them, the sequence an entity starts
            // on (the original's GetAttachment takes the bones as animated).
            // That differs from the bind pose for some: drknobantique's bone
            // rests a quarter turn from its bind, and its camera_position
            // with it, beside the door rather than before it. Without
            // animation data, the bind pose: the bone's rest place (the
            // inverse of its pose-to-bone matrix, R^T (x - t)).
            std::vector<formats::MdlMatrix> rest;
            if (!mdl.sequences.empty() && mdl.sequences.front().animation >= 0 && mdl.data) {
                try {
                    rest = formats::mdl_world_transforms(
                        mdl.bones, mdl.sample_animation(static_cast<std::size_t>(mdl.sequences.front().animation), 0));
                } catch (const formats::FormatError&) {
                    rest.clear();
                }
            }
            if (rest.size() != mdl.bones.size()) {
                rest.assign(mdl.bones.size(), formats::MdlMatrix{});
                for (std::size_t b = 0; b < mdl.bones.size(); ++b) {
                    const auto& inv = mdl.bones[b].pose_to_bone;
                    for (int r = 0; r < 3; ++r) {
                        for (int c = 0; c < 3; ++c) {
                            rest[b][r][c] = inv[c][r];
                        }
                        rest[b][r][3] = -(inv[0][r] * inv[0][3] + inv[1][r] * inv[1][3] + inv[2][r] * inv[2][3]);
                    }
                }
            }
            // The attachment's offset and axes (the columns of its
            // rotation) carried by its bone's.
            for (const formats::MdlAttachment& at : mdl.attachments) {
                if (at.bone < 0 || static_cast<std::size_t>(at.bone) >= mdl.bones.size()) {
                    continue;
                }
                const formats::MdlMatrix& m = rest[static_cast<std::size_t>(at.bone)];
                ModelFile::Attachment out;
                out.name = lower(at.name);
                for (int r = 0; r < 3; ++r) {
                    out.origin[r] = m[r][0] * at.local[0][3] + m[r][1] * at.local[1][3] + m[r][2] * at.local[2][3] + m[r][3];
                    for (int c = 0; c < 3; ++c) {
                        out.axes[c][r] = m[r][0] * at.local[0][c] + m[r][1] * at.local[1][c] + m[r][2] * at.local[2][c];
                    }
                }
                file->attachments.push_back(std::move(out));
            }
        } catch (const std::exception&) {
            file.reset();
        }
    }
    model_files_.emplace(path, file);
    return file;
}

std::optional<formats::Vec3> World::model_eye(const std::string& model) const {
    const auto file = model.empty() ? nullptr : model_file(formats::normalize_game_path(model));
    if (!file || (file->eye[0] == 0.0f && file->eye[1] == 0.0f && file->eye[2] == 0.0f)) {
        return std::nullopt;
    }
    return file->eye;
}

std::optional<formats::Vec3> World::attachment_position(EntityId id, std::string_view name) const {
    const auto frame = attachment_frame(id, name);
    return frame ? std::optional(frame->origin) : std::nullopt;
}

std::optional<World::LockView> World::lock_view(EntityId id) const {
    const Entity* e = entity(id);
    if (!e) {
        return std::nullopt;
    }
    const auto from = attachment_position(id, "camera_position"), to = attachment_position(id, "camera_target");
    if (from && to) {
        return LockView{*from, *to};
    }
    // Straight out from the leaf it hangs on, off the face it is on; without
    // one, the way it is turned.
    const auto carried = render_transform(id);
    const formats::Vec3 at = carried ? carried->apply(e->origin()) : e->origin();
    const float yaw = e->yaw() / 57.2957795f;
    float ox = std::cos(yaw), oy = std::sin(yaw);
    const Entity* leaf = entity(e->parent());
    const std::string_view model = leaf ? leaf->value("model") : std::string_view{};
    const auto index = model.starts_with("*")
                           ? static_cast<std::size_t>(std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10))
                           : std::size_t{0};
    if (index > 0 && index < bsp_.models.size()) {
        const formats::BspModel& m = bsp_.models[index];
        const float wide = m.maxs[0] - m.mins[0], deep = m.maxs[1] - m.mins[1];
        if (std::min(wide, deep) < 0.5f * std::max(wide, deep)) {
            Transform pose = Transform::translate(leaf->origin());
            if (const auto moved = render_transform(leaf->id())) {
                pose = moved->after(pose);
            }
            formats::Vec3 middle{};
            for (std::size_t k = 0; k < 3; ++k) {
                middle[k] = (m.mins[k] + m.maxs[k]) * 0.5f;
            }
            formats::Vec3 off = middle;
            off[wide < deep ? 0 : 1] += 1.0f;
            const formats::Vec3 a = pose.apply(middle), b = pose.apply(off);
            const float x = b[0] - a[0], y = b[1] - a[1], n = std::sqrt(x * x + y * y);
            if (n > 0.5f) {
                const float side = x * (at[0] - a[0]) + y * (at[1] - a[1]) < 0 ? -1.0f : 1.0f;
                ox = side * x / n;
                oy = side * y / n;
            }
        }
    }
    return LockView{{at[0] + 20.0f * ox, at[1] + 20.0f * oy, at[2] + 3.0f}, at};
}

std::optional<World::AttachmentFrame> World::attachment_frame(EntityId id, std::string_view name) const {
    const Entity* e = entity(id);
    if (!e) {
        return std::nullopt;
    }
    const std::string model = drawn_model(*e, rules_);
    const auto file = model.empty() ? nullptr : model_file(formats::normalize_game_path(model));
    if (!file) {
        return std::nullopt;
    }
    for (const ModelFile::Attachment& at : file->attachments) {
        if (formats::iequals(at.name, name)) {
            formats::Vec3 angles{};
            std::sscanf(std::string(e->value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
            Transform pose = angle_pose(e->origin(), angles);
            if (const auto moved = render_transform(id)) {
                pose = moved->after(pose);
            }
            AttachmentFrame out;
            out.origin = pose.apply(at.origin);
            const formats::Vec3 zero = pose.apply({0, 0, 0});
            for (std::size_t c = 0; c < 3; ++c) {
                const formats::Vec3 end = pose.apply(at.axes[c]);
                formats::Vec3 v{end[0] - zero[0], end[1] - zero[1], end[2] - zero[2]};
                const float n = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                if (n > 0) {
                    v = {v[0] / n, v[1] / n, v[2] / n};
                }
                out.axes[c] = v;
            }
            return out;
        }
    }
    return std::nullopt;
}

const World::ModelSequence* World::model_sequence(std::string_view model, std::string_view label) const {
    const std::string path = formats::normalize_game_path(model);
    auto it = model_sequences_.find(path);
    if (it == model_sequences_.end()) {
        it = model_sequences_.emplace(path, std::map<std::string, ModelSequence, std::less<>>{}).first;
        // Depth first through the includes, the first of a label kept; "#0"
        // the model's first sequence.
        std::vector<std::string> stack{path}, seen;
        while (!stack.empty() && seen.size() < 64) {
            const std::string at = stack.back();
            stack.pop_back();
            if (std::find(seen.begin(), seen.end(), at) != seen.end()) {
                continue;
            }
            seen.push_back(at);
            const auto file = model_file(at);
            if (!file) {
                continue;
            }
            for (const auto& [name, sequence] : file->sequences) {
                if (it->second.empty()) {
                    it->second.emplace("#0", sequence);
                }
                it->second.emplace(name, sequence);
            }
            for (auto inc = file->includes.rbegin(); inc != file->includes.rend(); ++inc) {
                stack.push_back(*inc);
            }
        }
    }
    const auto found = it->second.find(lower(label));
    return found == it->second.end() ? nullptr : &found->second;
}

std::optional<std::string> World::sequence_label(std::string_view model, int index) const {
    if (index < 0) {
        return std::nullopt;
    }
    // The order model_sequence walks them in.
    std::vector<std::string> stack{formats::normalize_game_path(model)}, seen, labels;
    while (!stack.empty() && seen.size() < 64) {
        const std::string at = stack.back();
        stack.pop_back();
        if (std::find(seen.begin(), seen.end(), at) != seen.end()) {
            continue;
        }
        seen.push_back(at);
        const auto file = model_file(at);
        if (!file) {
            continue;
        }
        for (const auto& [name, sequence] : file->sequences) {
            if (std::find(labels.begin(), labels.end(), name) == labels.end()) {
                labels.push_back(name);
                if (labels.size() > static_cast<std::size_t>(index)) {
                    return labels.back();
                }
            }
        }
        for (auto inc = file->includes.rbegin(); inc != file->includes.rend(); ++inc) {
            stack.push_back(*inc);
        }
    }
    return std::nullopt;
}

std::optional<float> World::sequence_seconds(std::string_view model, std::string_view label) const {
    const ModelSequence* s = model_sequence(model, label);
    return s ? std::optional(s->seconds) : std::nullopt;
}

bool World::sequence_loops(std::string_view model, std::string_view label) const {
    const ModelSequence* s = model_sequence(model, label);
    return s && s->loops;
}

bool npc_character_name(std::string_view classname) {
    static constexpr std::string_view kNot[] = {"npc_VCamera", "npc_VCameraSecurity", "npc_payphone", "npc_VFrenzyShadow",
                                                "npc_VNewscaster"};
    return !classname.starts_with("npc_maker") &&
           std::none_of(std::begin(kNot), std::end(kNot), [&](std::string_view n) { return classname == n; });
}

bool npc_solid_class(std::string_view classname) {
    static constexpr std::string_view kNot[] = {"npc_VRat", "npc_VScurrying", "npc_VProneDialog", "npc_VTaxiDriver"};
    return npc_character_class(classname) &&
           std::none_of(std::begin(kNot), std::end(kNot), [&](std::string_view n) { return classname == n; });
}

bool scurrying_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VRat") || formats::iequals(classname, "npc_VScurrying");
}

bool dog_class(std::string_view classname) { return formats::iequals(classname, "npc_VDog"); }
bool animal_npc_class(std::string_view classname) {
    return scurrying_class(classname) || dog_class(classname) || formats::iequals(classname, "npc_VAnimal");
}

bool animal(const Entity& e) {
    if (animal_npc_class(e.classname())) {
        return true;
    }
    if (!npc_character_class(e.classname())) {
        return false;
    }
    std::string model(e.value("model"));
    std::transform(model.begin(), model.end(), model.begin(), [](char c) {
        return c == '\\' ? '/' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    });
    static constexpr std::string_view kModels[] = {"/monster/rat/", "/monster/cat/", "/monster/dog/"};
    return std::any_of(std::begin(kModels), std::end(kModels),
                       [&](std::string_view m) { return model.find(m) != std::string::npos; });
}

bool dog(const Entity& e) {
    static constexpr std::string_view kDog = "dog";
    const std::string_view model = e.value("model");
    return dog_class(e.classname()) &&
           std::search(model.begin(), model.end(), kDog.begin(), kDog.end(), [](char a, char b) {
               return std::tolower(static_cast<unsigned char>(a)) == b;
           }) != model.end();
}

NpcHull npc_hull(const Entity& e) {
    // (The class first: the key is looked for only on the two that shrink.)
    const bool wolf = werewolf_class(e.classname());
    if ((wolf || tzimisce_runner_class(e.classname())) && e.value("small_hull") == "1") {
        return wolf ? NpcHull{kWerewolfSmallHullMins, kWerewolfSmallHullMaxs}
                    : NpcHull{kRunnerSmallHullMins, kRunnerSmallHullMaxs};
    }
    const Npc* const npc = e.as_npc();
    if (npc && npc->ming_transformed()) {
        return {kMingXiaoHullMins, kMingXiaoHullMaxs};
    }
    if (npc && npc->hengeyokai_changed()) {
        return {kHengeyokaiHullMins, kHengeyokaiHullMaxs};
    }
    // A severed tentacle of Ming Xiao's: the hull its last CHANGE_MODEL gave
    // it, else the human one its constructor set.
    if (npc && npc->ming_xiao_tentacle()) {
        const std::size_t hull = npc->ming_xiao_tentacle()->hull;
        if (hull == kMingTentacleHull) {
            return {kMingTentacleHullMins, kMingTentacleHullMaxs};
        }
        if (hull == kMingXiaoHull) {
            return {kMingXiaoHullMins, kMingXiaoHullMaxs};
        }
    }
    return npc_hull(e.classname());
}

bool werewolf_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VWerewolf");
}

NpcHull npc_hull(std::string_view classname) {
    if (werewolf_class(classname)) {
        return {kWerewolfHullMins, kWerewolfHullMaxs};
    }
    if (tzimisce_runner_class(classname)) {
        return {kRunnerHullMins, kRunnerHullMaxs};
    }
    if (tzimisce_creation_class(classname)) {
        return {kTzimisceHullMins, kTzimisceHullMaxs};
    }
    if (tzimisce_headclaw_class(classname)) {
        return {kTzimisce2HullMins, kTzimisce2HullMaxs};
    }
    if (gargoyle_class(classname)) {
        return {kGargoyleHullMins, kGargoyleHullMaxs};
    }
    return scurrying_class(classname) ? NpcHull{kRatHullMins, kRatHullMaxs} : NpcHull{kNpcHullMins, kNpcHullMaxs};
}

bool World::portal_open(int portal) const {
    const auto it = portals_.find(portal);
    return it == portals_.end() || it->second;
}

void World::set_portal_open(int portal, bool open) {
    auto [it, inserted] = portals_.try_emplace(portal, open);
    if (inserted || it->second != open) {
        it->second = open;
        touch();
    }
}

void World::set_light_pattern(std::size_t style, std::string_view pattern) {
    if (style >= kFirstSwitchableStyle && style < kLightStyleCount && style_patterns_[style] != pattern) {
        style_patterns_[style] = std::string(pattern);
        touch();
    }
}

float World::light_style_value(std::size_t style, double time) const {
    if (!light_style_on(style)) {
        return 0.0f;
    }
    const std::string& pattern = style_patterns_[style];
    if (pattern.empty()) {
        return 1.0f;
    }
    const char c = pattern[static_cast<std::size_t>(std::max(time, 0.0) * 10.0) % pattern.size()];
    return static_cast<float>(std::clamp(std::tolower(static_cast<unsigned char>(c)) - 'a', 0, 25)) / 12.0f;
}

void World::set_light_style(std::size_t style, bool on) {
    if (style >= kFirstSwitchableStyle && style < kLightStyleCount && style_on_[style] != on) {
        style_on_[style] = on;
        touch();
    }
}

bool World::set_model(EntityId id, std::string_view model) {
    Entity* e = entity(id);
    if (!e || e->removed() || model.empty()) {
        return false;
    }
    // Precached first (PrecacheModel): one that does not load sets nothing.
    if (model.front() == '*') {
        const auto index = std::strtoul(std::string(model.substr(1)).c_str(), nullptr, 10);
        if (index == 0 || index >= bsp_.models.size()) {
            return false;
        }
    } else if (files_ && !files_->exists(formats::normalize_game_path(std::string(model)))) {
        return false;
    }
    e->set_value("model", std::string(model));
    model_changes_.push_back(id);
    touch();
    return true;
}

Transform World::map_turn(const Entity& e) {
    const std::string_view model = e.value("model");
    if (!model.empty() && model.front() == '*') {
        Transform turn = e.rest().value_or(Transform{});
        turn.translation = {};
        return turn;
    }
    formats::Vec3 angles{};
    std::sscanf(std::string(e.value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    return angle_pose({0, 0, 0}, angles);
}

void World::moved_by_script(EntityId id) {
    // OpenBL's: the body is moved with it, and woken to settle where it is
    // (the original's SetAbsOrigin leaves a VPhysics object where it was).
    if (physics_.has(id)) {
        physics_.sync(*this, id);
        physics_.wake(id);
    }
    note_moved(id);
}

bool World::set_origin(EntityId id, const formats::Vec3& to) {
    Entity* e = entity(id);
    if (!e || e->removed()) {
        return false;
    }
    if (auto* p = dynamic_cast<Player*>(e)) {
        return p->teleport(*this, to);
    }
    // Its motion moved by what takes its origin there (in its parents'
    // frame, if they carry it).
    Transform own = e->motion().value_or(Transform{});
    formats::Vec3 target = to;
    if (const auto carried = carrier(*e)) {
        target = inverse(*carried).apply(to);
    }
    const formats::Vec3 at = own.apply(e->origin());
    for (int k = 0; k < 3; ++k) {
        own.translation[k] += target[k] - at[k];
    }
    e->set_motion(*this, own);
    moved_by_script(id);
    return true;
}

bool World::set_angles(EntityId id, const formats::Vec3& angles) {
    Entity* e = entity(id);
    if (!e || e->removed()) {
        return false;
    }
    if (auto* p = dynamic_cast<Player*>(e)) {
        p->turn_view(angles[1]);
        return true;
    }
    // The turn its motion must give it, from its map turn to `angles` in
    // the world (under its parents' turn), its origin left where it is.
    Transform parents;
    if (const auto carried = carrier(*e)) {
        parents = *carried;
        parents.translation = {0, 0, 0};
    }
    const formats::Vec3 at = e->motion().value_or(Transform{}).apply(e->origin());
    Transform own = inverse(parents).after(angle_pose({0, 0, 0}, angles)).after(inverse(map_turn(*e)));
    const formats::Vec3 turned = own.apply(e->origin());
    own.translation = {at[0] - turned[0], at[1] - turned[1], at[2] - turned[2]};
    e->set_motion(*this, own);
    moved_by_script(id);
    return true;
}

formats::Vec3 World::world_angles(EntityId id) const {
    const Entity* e = entity(id);
    if (!e) {
        return {};
    }
    if (player_ && id == player_->id()) {
        return player_->angles();
    }
    formats::Vec3 angles{};
    std::sscanf(std::string(e->value("angles")).c_str(), "%f %f %f", &angles[0], &angles[1], &angles[2]);
    const std::string_view model = e->value("model");
    const auto moved = render_transform(id);
    if (!moved || (!model.empty() && model.front() == '*')) {
        return angles;
    }
    const formats::Vec3 a = rotation_angles(moved->after(angle_pose({0, 0, 0}, angles)).rotation);
    return {a[0] + 0.0f, a[1] + 0.0f, a[2] + 0.0f}; // (No -0: scripts print them.)
}

float World::fade_alpha(const Fade& f) const {
    const double t = time_ - f.start;
    const double d = std::max(static_cast<double>(f.duration), 0.0), h = std::max(static_cast<double>(f.hold), 0.0);
    double level = 0;
    switch (f.kind) {
    case Fade::Kind::Out:
    case Fade::Kind::Stay:
        level = d > 0 ? t / d : 1.0;
        break;
    case Fade::Kind::OutIn:
        level = t < d + h ? (d > 0 ? t / d : 1.0) : (d > 0 ? (2 * d + h - t) / d : 0.0);
        break;
    case Fade::Kind::In:
        level = d > 0 ? (h + d - t) / d : (t < h ? 1.0 : 0.0);
        break;
    }
    return f.alpha * static_cast<float>(std::clamp(level, 0.0, 1.0));
}

bool World::fade_over(const Fade& f) const {
    const double t = time_ - f.start;
    const double d = std::max(static_cast<double>(f.duration), 0.0), h = std::max(static_cast<double>(f.hold), 0.0);
    switch (f.kind) {
    case Fade::Kind::Stay:
        return false;
    case Fade::Kind::OutIn:
        return t > 2 * d + h;
    default:
        return t > d + h;
    }
}

World::FadeView World::screen_fade_view() const {
    FadeView view;
    int count = 0;
    for (const Fade& f : fades_) {
        if (fade_over(f)) {
            continue;
        }
        ++count;
        for (std::size_t k = 0; k < 3; ++k) {
            view.color[k] += f.color[k];
        }
        view.alpha = std::max(view.alpha, fade_alpha(f));
        view.modulate = view.modulate || f.modulate;
    }
    for (float& c : view.color) {
        c = count > 0 ? c / static_cast<float>(count) : 0.0f;
    }
    return view;
}

} // namespace openbl::sim
