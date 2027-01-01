#include "openbl/sim/area.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/disciplines.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>

namespace openbl::sim {

AreaType area_type(const World& world) {
    const auto spawn = world.find_by_class("worldspawn");
    const Entity* ws = spawn.empty() ? nullptr : world.entity(spawn.front());
    return static_cast<AreaType>(ws ? std::clamp(static_cast<int>(ws->number("safearea", 0.0f)), 0, 2) : 0);
}

void area_changed(World& world) {
    Player* player = world.player();
    Character* c = player ? player->character() : nullptr;
    if (!c) {
        return;
    }
    switch (area_type(world)) {
    case AreaType::Elysium:
        player->request_holster();
        end_all_disciplines(*c);
        world.touch();
        break;
    case AreaType::Safe:
        end_discipline(*c, "Celerity");
        end_discipline(*c, "Protean");
        world.touch();
        break;
    case AreaType::Combat:
        break;
    }
}

void announce_area(World& world) {
    const Player* player = world.player();
    if (!player || !player->character()) {
        return;
    }
    if (world.cops().pursuing() > 0 || world.cops().heightened()) {
        world.infobar("Area_Type_CopAlert");
        return;
    }
    // Without their sounds (the owner's wish: too much at every door).
    switch (area_type(world)) {
    case AreaType::Combat:
        world.infobar_silent("Area_Type_Combat");
        break;
    case AreaType::Safe:
        world.infobar_silent("Area_Type_Safe");
        break;
    case AreaType::Elysium:
        world.infobar_silent("Area_Type_Elysium");
        break;
    }
}

bool hands_barred(const World& world) { return in_elysium(world) && !world.frenzy().frenzying(); }

bool weapon_barred(const World& world, std::string_view type) {
    return type.starts_with("weapon_") && hands_barred(world);
}

bool discipline_barred(const World& world, std::string_view discipline) {
    return in_elysium(world) &&
           !(world.lockpicking() != kNoEntity && formats::iequals(discipline, "Corpus_Vampirus"));
}

bool feeds_unnoticed(const World& world) {
    constexpr double kSeenLately = 3.0; // 0x10449258.
    return area_type(world) != AreaType::Combat && !world.perception().player_seen_since(world, world.time() - kSeenLately);
}

} // namespace openbl::sim
