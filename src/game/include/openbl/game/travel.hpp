#pragma once

// Travelling between the hubs (docs/scripting/travel.md): the cab driver's
// world map and the sewers' map, as client.dll's map screen lays them out,
// and the loading screen's tips (vdata/system/loadingtips.txt).

#include "openbl/formats/keyvalues.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::game {

// One destination on a travel map, in client.dll's order (0x102d26fc...):
// its picture (interface/WorldMap/<name>, highlighted <name>HL; the sewers'
// under interface/SewerMap), the map it goes to, and where it is drawn in a
// 1024x768 screen: its texture's size and the part of it shown.
struct TravelDestination {
    std::string_view id; // For mods that change it (docs/MODS.md#travel).
    std::string_view world_picture, sewer_picture;
    std::string_view map;
    std::string_view open_flag; // The G variable that offers it (vampire.dll, 0x1058f668).
    int texture_w = 0, texture_h = 0;
    int w = 0, h = 0, x = 0, y = 0;
};
// The twelve (the sewers' differ in the 609's place: 0x102d24b0 against the
// cab's 0x102d25d0).
std::array<TravelDestination, 12> travel_destinations(bool sewer);
// What picking a place runs (client.dll's worldmap_transition arguments): the
// landmark and trigger of the map left, and the map.
struct TravelTransition {
    std::string landmark, trigger, map;
    bool at_landmark = false; // At the landmark itself, whatever its flags: a mod's place.
    bool any_way = false;     // Without that trigger too (World::travel_to): a mod has changed the travel maps.
};

// vdata/system/loadingtips.txt: the loading screen's tips.
struct LoadingTip {
    std::string type;      // "Game" (how to play) or "World" (the setting).
    int story_state = 0;   // G.Story_State it shows at.
    std::string size;      // "Small" or "Large".
    std::string template_name; // Only for this player template (Player_Brujah); empty: all.
    std::string text;
};
std::vector<LoadingTip> parse_loading_tips(const formats::KvDocument& doc);
// A tip for the story state and the player's template, picked at random
// among those that fit; if none does, one for story state 0 (client.dll
// 0x10151c9e); nothing if none of those fits either.
std::optional<LoadingTip> pick_loading_tip(const std::vector<LoadingTip>& tips, int story_state,
                                           std::string_view template_name, std::mt19937& rng);

} // namespace openbl::game
