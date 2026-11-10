#include "openbl/sim/npc.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/damage.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>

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

void Npc::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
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
