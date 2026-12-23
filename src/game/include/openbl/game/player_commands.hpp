#pragma once

// vampire.dll's console commands on the player that need only the simulation
// (docs/UI.md#the-games-commands). Scripts run them, mostly through the
// aliases of the mods' autoexec.cfg and user.cfg; like the original's, they
// ask for no sv_cheats.

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace openbl::sim {
class Character;
class Player;
class World;
} // namespace openbl::sim

namespace openbl::game {

struct PlayerCommand {
    const char* name;
    const char* help;
};
// blood, faith, vdmg, vstats, vclan, vgender_int, vhistory, infobar_message,
// npc_ignore_player and remove_entities_by_class.
std::span<const PlayerCommand> player_commands();
// Runs one (args[0] its name) on the player; what it prints.
std::string run_player_command(sim::World& world, sim::Player& player, const std::vector<std::string>& args);

// vdiscipline_int's first half (vampire.dll 0x100d8490): the discipline named
// ("Auspex"), numbered ("3", its place in stats.txt) or on a hotkey ("#2")
// becomes the one shown. False if there is none such, or the character does
// not have it.
bool select_discipline(sim::Character& character, std::string_view which);

} // namespace openbl::game
