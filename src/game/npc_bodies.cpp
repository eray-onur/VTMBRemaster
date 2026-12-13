#include "openbl/game/npc_bodies.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <algorithm>
#include <iterator>

namespace openbl::game {

bool disposition_idle_class(std::string_view classname) {
    static constexpr std::string_view kClasses[] = {
        "npc_VHuman",       "npc_VHumanCombatant", "npc_VPedestrian",  "npc_VDialogPedestrian",  "npc_VCop",
        "npc_VGuard1",      "npc_VTaxiDriver",     "npc_VHunter",      "npc_VYukie",             "npc_VHumanCombatPatrol",
        "npc_VSabbatGunman", "npc_VStalker",       "npc_VProneDialog", "npc_VVampire",           "npc_VBrujah",
        "npc_VGangrel",     "npc_VLasombra",       "npc_VMalkavian",   "npc_VNosferatu",         "npc_VToreador",
        "npc_VTremere",     "npc_VVentrue",        "npc_VVampireBoss"};
    if (classname.size() < 5 || !formats::iequals(classname.substr(0, 5), "npc_V")) {
        return false; // As all of them begin: most entities go no further.
    }
    return std::any_of(std::begin(kClasses), std::end(kClasses),
                       [&](std::string_view c) { return formats::iequals(c, classname); });
}

NpcBodies::Npc& NpcBodies::npc(sim::EntityId id) {
    auto it = npcs_.find(id);
    if (it == npcs_.end()) {
        ConversationBody body([this, id](std::string_view label) { return find_(id, label); },
                              [this, id] { return heaviest_(id); }, static_cast<std::uint32_t>(id) * 2654435761u + 7u);
        it = npcs_.emplace(id, Npc{std::move(body)}).first;
    }
    return it->second;
}

ConversationBody& NpcBodies::body(sim::EntityId id) {
    return npc(id).body;
}

bool NpcBodies::has_stances(sim::EntityId id, const std::string& animation) {
    return formats::iequals(body(id).stances(animation).idle[0].label, "stance_" + animation + "_idle_1");
}

std::vector<sim::EntityId> NpcBodies::update(float now, std::span<const Idle> npcs,
                                             const std::function<bool(sim::EntityId)>& in_view, std::mt19937& rng) {
    for (auto& [id, n] : npcs_) {
        n.was_active = n.active;
        n.active = false;
    }
    std::vector<sim::EntityId> looking;
    for (const Idle& idle : npcs) {
        if (!idle.disposition) {
            continue;
        }
        Npc& n = npc(idle.id);
        n.body.set_disposition(*idle.disposition, now);
        if (!n.seen) {
            n.seen = true;
            n.body.begin(now, static_cast<float>((static_cast<std::uint32_t>(idle.id) * 2654435761u >> 8) % 1000u) / 1000.0f);
            n.next_pick = now;
        } else if (!n.was_active) {
            n.body.expire(now);
            n.next_pick = now;
        }
        n.body.update(now, false, ConversationBody::Picks::Twice);
        n.active = true;
        if (now >= n.next_pick) {
            n.next_pick = now + 5.0f;
            if (idle.look_around && (!in_view || in_view(idle.id))) {
                const int chance = std::min(30, 5 * (idle.enemy_sightings + 2));
                if (std::uniform_int_distribution<int>(0, 99)(rng) < chance) {
                    looking.push_back(idle.id);
                }
            }
        }
    }
    return looking;
}

void NpcBodies::keep(sim::EntityId id) {
    Npc& n = npc(id);
    n.seen = true;
    n.active = true;
}

std::optional<NpcBodies::Shown> NpcBodies::shown(sim::EntityId id) const {
    const auto it = npcs_.find(id);
    if (it == npcs_.end() || !it->second.active || it->second.body.label().empty()) {
        return std::nullopt;
    }
    const ConversationBody& b = it->second.body;
    return Shown{b.label(), b.number(), b.start_cycle()};
}

std::uint64_t NpcBodies::signature() const {
    std::uint64_t sum = 0;
    for (const auto& [id, n] : npcs_) {
        if (n.active) {
            sum = sum * 1099511628211ull + (static_cast<std::uint64_t>(id) << 32 | n.body.number());
        }
    }
    return sum;
}

} // namespace openbl::game
