#include "openbl/sim/follower.hpp"

#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace openbl::sim {

FollowerType FollowerRules::find(std::string_view name, bool* known) const {
    FollowerType t;
    const auto it = std::find_if(types.begin(), types.end(),
                                 [&](const FollowerType& f) { return formats::iequals(f.name, name); });
    if (known) {
        *known = it != types.end();
    }
    if (it != types.end()) {
        t = *it;
    } else if (!types.empty()) {
        t = types.front();
    }
    t.walk_to = std::max(t.walk_to, t.backaway + kFollowerOverlap);
    t.run_to = std::max(t.run_to, t.walk_to + kFollowerOverlap);
    return t;
}

FollowerRules FollowerRules::from_rules_txt(const formats::KvDocument& doc) {
    FollowerRules r;
    for (const formats::KvNode& root : doc.roots) {
        const formats::KvNode* info = root.find("Npc_Follower_Info");
        if (!info) {
            continue;
        }
        for (const formats::KvNode& block : info->children) {
            if (!block.is_block) {
                continue;
            }
            FollowerType t;
            t.name = block.key;
            const auto number = [&](std::string_view key, float& out) {
                if (const formats::KvNode* n = block.find(key); n && !n->value.empty()) {
                    out = static_cast<float>(std::atof(n->value.c_str()));
                }
            };
            number("DistanceBackaway", t.backaway);
            number("DistanceWalkTo", t.walk_to);
            number("DistanceRunTo", t.run_to);
            r.types.push_back(std::move(t));
        }
    }
    if (r.types.empty()) {
        r.types.push_back({"Default", 64.0f, 100.0f, 150.0f}); // rules.txt's.
    }
    return r;
}

EntityId resolve_follower_boss(const World& world, EntityId self, std::string_view name) {
    const Player* player = world.player();
    const EntityId the_player = player ? player->id() : kNoEntity;
    EntityId found = self;
    if (formats::iequals(name, "!player") || formats::iequals(name, "!friend") ||
        formats::iequals(name, "!nearestfriend") || formats::iequals(name, "Player")) {
        found = the_player;
    } else if (formats::iequals(name, "!self") || formats::iequals(name, "!target1") ||
               formats::iequals(name, "!enemy")) {
        found = self;
    } else if (!name.empty()) {
        const auto named = world.find_by_name(name);
        if (!named.empty()) {
            found = named.front();
        }
    }
    return found == self ? kNoEntity : found;
}

} // namespace openbl::sim
