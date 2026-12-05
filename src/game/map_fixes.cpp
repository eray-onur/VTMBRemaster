#include "openbl/game/map_fixes.hpp"

#include "openbl/formats/keyvalues.hpp"

#include <string>

namespace openbl::game {
namespace {

using Pairs = formats::BspEntityPairs;

std::string_view value_of(const Pairs& e, std::string_view key) {
    for (const auto& [k, v] : e) {
        if (formats::iequals(k, key)) {
            return v;
        }
    }
    return {};
}

void set_value(Pairs& e, std::string_view key, std::string_view value) {
    for (auto& [k, v] : e) {
        if (formats::iequals(k, key)) {
            v = std::string(value);
            return;
        }
    }
    e.emplace_back(std::string(key), std::string(value));
}

// The entity of `classname` named `name` (and, if given, with `key` set to
// `value`); null if none.
Pairs* find(std::vector<Pairs>& entities, std::string_view classname, std::string_view name,
            std::string_view key = {}, std::string_view value = {}) {
    for (Pairs& e : entities) {
        if (formats::iequals(value_of(e, "classname"), classname) && formats::iequals(value_of(e, "targetname"), name) &&
            (key.empty() || value_of(e, key) == value)) {
            return &e;
        }
    }
    return nullptr;
}

// Replaces the `nth` (0 first) output `output` whose value is `from` with `to`.
bool replace_output(Pairs& e, std::string_view output, std::string_view from, std::string_view to, int nth) {
    int seen = 0;
    for (auto& [k, v] : e) {
        if (formats::iequals(k, output) && v == from) {
            if (seen++ == nth) {
                v = std::string(to);
                return true;
            }
        }
    }
    return false;
}

int observatory(std::vector<Pairs>& entities) {
    int made = 0;
    // The crush stops one telescope door twice and the other never:
    // OnBeginCrushAnimation sends rotdoor1 StopMoving twice; the second was
    // meant for rotdoor2.
    if (Pairs* wolf = find(entities, "npc_VWerewolf", "werewolf")) {
        made += replace_output(*wolf, "OnBeginCrushAnimation", "rotdoor1,StopMoving,,2.5,-1,,",
                               "rotdoor2,StopMoving,,2.5,-1,,", 1)
                    ? 1
                    : 0;
        // The cutscene queues tram_to_station 210 s ahead for the countdown's
        // end, and nothing cancels it: on the crush's route it could reverse
        // the car with the player riding out (a soft-lock). The crush calls
        // the car itself, then switches the relay off a second later, so the
        // queued call does nothing.
        const std::string disable = "tram_to_station,Disable,,1,-1,,";
        bool has = false;
        for (const auto& [k, v] : *wolf) {
            has = has || (formats::iequals(k, "OnBeginCrushAnimation") && v == disable);
        }
        if (!has && find(entities, "logic_relay", "tram_to_station")) {
            wolf->emplace_back("OnBeginCrushAnimation", disable);
            ++made;
        }
    }
    // Both skylights' broken models are named skylight_damaged, so breaking
    // either shows both: each gets its own name (by the skylight it sits
    // in), and each skylight's relay shows its own.
    struct Skylight {
        const char* origin;
        const char* relay;
        const char* name;
    };
    for (const Skylight& s : {Skylight{"-232 -259.753 328", "skylight_1_relay", "skylight_1_damaged"},
                              Skylight{"-812 320.247 328", "skylight_2_relay", "skylight_2_damaged"}}) {
        Pairs* model = find(entities, "prop_dynamic", "skylight_damaged", "origin", s.origin);
        Pairs* relay = find(entities, "logic_relay", s.relay);
        if (!model || !relay) {
            continue;
        }
        set_value(*model, "targetname", s.name);
        if (replace_output(*relay, "OnTrigger", "skylight_damaged,ScriptUnhide,,0,-1,,",
                           std::string(s.name) + ",ScriptUnhide,,0,-1,,", 0)) {
            ++made;
        }
    }
    return made;
}

} // namespace

int apply_map_fixes(std::string_view map, formats::BspFile& bsp) {
    int made = 0;
    if (formats::iequals(map, "sp_observatory_2")) {
        made = observatory(bsp.entity_pairs);
    }
    if (made > 0 && bsp.entities.size() == bsp.entity_pairs.size()) {
        // The last-value-per-key list, as the parser makes it.
        for (std::size_t i = 0; i < bsp.entities.size(); ++i) {
            bsp.entities[i].clear();
            for (const auto& [k, v] : bsp.entity_pairs[i]) {
                bsp.entities[i][k] = v;
            }
        }
    }
    return made;
}

} // namespace openbl::game
