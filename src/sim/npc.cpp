#include "openbl/sim/npc.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace openbl::sim {
namespace {

// An item an NPC's keys name that can be carried: in vdata/items, not
// "hidden" (fists, claws, item_w_unarmed), not the "0" and "None" the maps
// write for nothing.
bool carriable(const Rules& rules, std::string_view item) {
    if (item.empty() || item == "0" || formats::iequals(item, "None")) {
        return false;
    }
    const auto def = rules.item_defs.find(std::string(item));
    return def != rules.item_defs.end() && def->second.type.find("hidden") == std::string::npos;
}

} // namespace

void Npc::fill_loot(World& world, bool dropped) {
    const Rules* rules = world.rules();
    if (!rules) {
        return;
    }
    loot_.clear();
    if (!dropped && carriable(*rules, value("additionalequipment"))) {
        loot_.emplace_back(value("additionalequipment"));
    }
    if (carriable(*rules, value("alternateequipment"))) {
        loot_.emplace_back(value("alternateequipment"));
    }
    if (const Character* c = world.character(id())) {
        for (const auto& [item, count] : c->items) {
            for (int i = 0; i < count; ++i) {
                loot_.push_back(item);
            }
        }
    }
    world.touch();
}

formats::Vec3 Npc::use_point() const {
    if (loot_.empty()) {
        return Entity::use_point(); // Alive: a talker's chest.
    }
    // Where the body lies (the game places the entity at its ragdoll).
    const formats::Vec3 p = position();
    return {p[0], p[1], p[2] + 12.0f};
}

bool Npc::use(World& world, EntityId activator) {
    if (loot_.empty() || !world.player() || activator != world.player()->id()) {
        return false;
    }
    fire_output(world, "OnUseBegin", activator);
    world.request_loot(id());
    return true;
}

bool Npc::take_item(World& world, std::size_t index, EntityId taker) {
    Player* player = world.player();
    Character* c = player ? player->character() : nullptr;
    if (index >= loot_.size() || !c) {
        return false;
    }
    const std::string item = loot_[index];
    loot_.erase(loot_.begin() + static_cast<std::ptrdiff_t>(index));
    ++c->items[item];
    fire_output(world, "OnItemRemove", taker);
    world.touch();
    return true;
}

bool Npc::input(World& world, std::string_view name, std::string_view parameter, EntityId, EntityId) {
    // UseInteresting (InputUseInteresting, 0x102c2a70): whether it goes
    // about its interesting places (docs/scripting/interesting_places.md).
    if (formats::iequals(name, "UseInteresting")) {
        set_value("use_interesting", parameter.empty() || parameter == "0" ? "0" : "1");
        world.touch();
        return true;
    }
    const bool setup = formats::iequals(name, "SetupPatrolType"), follow = formats::iequals(name, "FollowPatrolPath");
    if (!setup && !follow && !formats::iequals(name, "ClearPatrolPath")) {
        return false;
    }
    if (const Character* c = world.character(id()); c && dead(*c)) {
        return true;
    }
    ++patrol_epoch_;
    if (setup) {
        const PatrolSetup s = parse_patrol_setup(parameter);
        for (const std::string& w : s.warnings) {
            patrol_warnings_.push_back(w);
        }
        if (s.ok) {
            patrol_ = PatrolPath{s.type, s.repeats, s.kind, {}, -1};
        }
    } else if (follow) {
        std::vector<EntityId> points;
        std::size_t at = 0;
        while (at < parameter.size()) {
            const std::size_t end = std::min(parameter.find_first_of(" ,", at), parameter.size());
            if (end > at) {
                const std::string_view group = parameter.substr(at, end - at);
                const EntityId point = find_patrol_point(world, group);
                if (point == kNoEntity) {
                    patrol_warnings_.push_back("Could not find node with id " + std::string(group));
                    return true; // The whole call is dropped.
                }
                points.push_back(point);
            }
            at = end + 1;
        }
        if (!patrol_) {
            patrol_.emplace();
        }
        for (const EntityId point : points) {
            if (patrol_->points.size() < 64) {
                patrol_->points.push_back(point);
            }
        }
        patrol_->begin();
    } else {
        patrol_.reset();
    }
    world.touch();
    return true;
}

void Npc::advance_patrol() {
    if (patrol_ && !patrol_->advance()) {
        patrol_.reset();
    }
}

void Npc::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    if (patrol_) {
        formats::KvNode& p = formats::add_block(out, "patrol");
        formats::add_value(p, "type", std::to_string(patrol_->type));
        formats::add_value(p, "repeats", std::to_string(patrol_->repeats));
        formats::add_value(p, "kind", std::to_string(static_cast<int>(patrol_->kind)));
        formats::add_value(p, "index", std::to_string(patrol_->index));
        std::string points;
        for (const EntityId point : patrol_->points) {
            points += (points.empty() ? "" : " ") + std::to_string(point);
        }
        formats::add_value(p, "points", points);
    }
    if (script_ != kNoEntity) {
        formats::add_number(out, "script", script_);
        formats::add_number(out, "script_state", static_cast<int>(script_state_));
    }
    if (!loot_.empty()) {
        std::string all;
        for (const std::string& i : loot_) {
            all += (all.empty() ? "" : " ") + i;
        }
        formats::add_value(out, "loot", all);
    }
}

void Npc::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    patrol_.reset();
    if (const formats::KvNode* p = formats::block_of(in, "patrol")) {
        PatrolPath path;
        path.type = static_cast<int>(formats::number_of(*p, "type"));
        path.repeats = static_cast<int>(formats::number_of(*p, "repeats"));
        path.kind = static_cast<PatrolKind>(static_cast<int>(formats::number_of(*p, "kind")));
        path.index = static_cast<int>(formats::number_of(*p, "index"));
        const std::string points(formats::value_of(*p, "points"));
        std::size_t at = 0;
        while (at < points.size()) {
            const std::size_t sp = std::min(points.find(' ', at), points.size());
            if (sp > at) {
                path.points.push_back(static_cast<EntityId>(std::strtoul(points.substr(at, sp - at).c_str(), nullptr, 10)));
            }
            at = sp + 1;
        }
        patrol_ = std::move(path);
    }
    script_ = kNoEntity;
    script_state_ = ScriptState::None;
    ++script_epoch_;
    if (in.find("script")) {
        script_ = static_cast<EntityId>(formats::number_of(in, "script"));
        script_state_ = static_cast<ScriptState>(static_cast<int>(formats::number_of(in, "script_state")));
    }
    if (const formats::KvNode* n = in.find("loot")) {
        loot_.clear();
        std::size_t at = 0;
        const std::string& all = n->value;
        while (at < all.size()) {
            const std::size_t sp = std::min(all.find(' ', at), all.size());
            if (sp > at) {
                loot_.push_back(all.substr(at, sp - at));
            }
            at = sp + 1;
        }
    }
}

} // namespace openbl::sim
