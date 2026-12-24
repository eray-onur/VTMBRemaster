#include "openbl/game/player_commands.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/advancement.hpp"
#include "openbl/sim/character.hpp"
#include "openbl/sim/player.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <charconv>
#include <cstdlib>
#include <stdexcept>

namespace openbl::game {

namespace {

using Args = std::vector<std::string>;
using formats::iequals;

constexpr PlayerCommand kCommands[] = {
    {"blood", "Sets the player's blood pool (12 without a number)."},
    {"faith", "Sets the player's faith points (12 without a number)."},
    {"vdmg", "Damages the player."},
    {"vstats", "Lists the player's stats; vstats Buy|Get|Sell <trait> [times]."},
    {"vclan", "Changes the player's clan (a template's name or number)."},
    {"vgender_int", "Changes the player's gender (0 female, 1 male)."},
    {"vhistory", "Changes the player's history (its name or number, or none)."},
    {"infobar_message", "Shows an infobar message: its type's number, and its string's."},
    {"npc_ignore_player", "Toggle. NPCs will not hear or see the player."},
    {"remove_entities_by_class", "Removes the entities of a class."},
};

// A whole number, all of the text.
std::optional<int> number(std::string_view text) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    return error == std::errc() && end == text.data() + text.size() && !text.empty() ? std::optional(value) : std::nullopt;
}

// As the C library's atoi reads it.
int as_int(const Args& args, std::size_t i, int fallback) {
    return i < args.size() ? std::atoi(args[i].c_str()) : fallback;
}

std::string join(const Args& args, std::size_t from) {
    std::string out;
    for (std::size_t i = from; i < args.size(); ++i) {
        out += (i > from ? " " : "") + args[i];
    }
    return out;
}

// 0x100d51b0 and 0x100d5360: each does the other's work for the other kind,
// so the mods' "blood 12" also fills a hunter's faith.
std::string pool(sim::Character& c, const Args& args) {
    c.set(c.kindred ? "BloodPool" : "FaithPoints", as_int(args, 1, 12));
    return {};
}

std::string damage(sim::World& world, sim::Player& player, const Args& args) {
    if (args.size() < 2) {
        return {}; // 0x100d9ec0.
    }
    constexpr int kSlash = 4;
    const float amount = static_cast<float>(std::atof(args[1].c_str()));
    if (amount <= 0.0f) {
        // No blow, but OnTakeDamage ends a feed before it looks at how hard
        // it is (0x10163094): Prelude II's InterruptFeeding is "vdmg 0".
        if (player.feeding() != sim::kNoEntity && !player.feeding_rat()) {
            player.stop_feeding(world);
        }
        return {};
    }
    player.hurt(world, amount, kSlash);
    return {};
}

std::string list_stats(const sim::Character& c) {
    std::string out;
    for (const auto& category : c.rules().stats) {
        for (const auto& s : category.stats) {
            if (const auto v = c.stat(s.internal_name)) {
                out += s.internal_name + ": " + std::to_string(v->base);
                if (v->current != v->base) {
                    out += " (now " + std::to_string(v->current) + ")";
                }
                out += "\n";
            }
        }
    }
    return out;
}

std::string stats(sim::Character& c, const Args& args) {
    if (args.size() < 2) {
        return list_stats(c);
    }
    if (args.size() < 3) {
        return "Usage:  vstats Buy|Get|Sell <trait> [times]\n";
    }
    const std::string_view action = args[1];
    const formats::StatDef* def = c.rules().stat(args[2]);
    if (!def || !c.stat(def->internal_name)) {
        return "Unknown trait \"" + args[2] + "\"\n";
    }
    const std::string trait = def->internal_name;
    if (!iequals(action, "Buy") && !iequals(action, "Get") && !iequals(action, "Sell")) {
        return "Usage:  vstats Buy|Get|Sell <trait> [times]\n";
    }
    for (int i = std::clamp(as_int(args, 3, 1), 0, 100); i > 0; --i) {
        if (iequals(action, "Sell")) {
            if (c.stat(trait)->base <= std::max(def->min, 0)) {
                break;
            }
            c.add(trait, -1);
            c.add("Experience", sim::experience_cost(c, trait).value_or(0));
            continue;
        }
        if (iequals(action, "Buy")) {
            const auto cost = sim::experience_cost(c, trait);
            if (!cost || c.current("Experience") < *cost) {
                break;
            }
            c.add("Experience", -*cost);
        }
        // Get (CVStatList_t::IncBase, 0x10200d60): one more, up to the most;
        // a discipline not had, -1, takes two to its first dot.
        const int was = c.stat(trait)->base;
        if (def->max > def->min && was >= def->max) {
            break;
        }
        if (was < 0) {
            c.set_field("base_" + trait, was + 1);
            c.set_field(trait, std::max(c.current(trait) + 1, was + 1));
        } else {
            c.add(trait, 1);
        }
    }
    return trait + ": " + std::to_string(c.stat(trait)->base) + "\n";
}

std::string clan(sim::Character& c, const Args& args) {
    if (args.size() < 2) {
        return "Usage:  vclan <template>\n";
    }
    std::string name = join(args, 1);
    if (const auto n = number(name)) {
        name = c.rules().clan_template(*n); // OpenBL's: the clan's number, as pc.clan has it.
    } else if (c.rules().clan_number(name)) {
        name = c.rules().clan_template(*c.rules().clan_number(name));
    }
    try {
        c.change_clan(name);
    } catch (const std::invalid_argument&) {
        return "Unknown clan \"" + args[1] + "\"\n";
    }
    return {};
}

std::string gender(sim::Character& c, const Args& args) {
    if (args.size() < 2) {
        return "Usage:  vgender_int <0|1>\n";
    }
    std::optional<int> value = number(args[1]);
    if (!value) {
        value = iequals(args[1], "Female") ? 0 : iequals(args[1], "Male") ? 1 : -1;
    }
    if (*value != 0 && *value != 1) {
        return "Unknown gender \"" + args[1] + "\"\n";
    }
    c.set("Gender", *value);
    return {};
}

std::string history(sim::Character& c, const Args& args) {
    const auto& all = c.rules().histories;
    if (args.size() < 2) {
        const int now = c.history();
        return now < 0 ? "No history.\n" : all[static_cast<std::size_t>(now)].name + ": " +
                                               all[static_cast<std::size_t>(now)].description + "\n";
    }
    const std::string name = join(args, 1);
    int index = number(name).value_or(-1);
    for (std::size_t i = 0; i < all.size(); ++i) {
        if (iequals(all[i].internal_name, name)) {
            index = static_cast<int>(i);
            break;
        }
    }
    if (index < 0) {
        c.set_history(-1); // "none", -1, or a name there is not (0x100d6de2).
    } else if (!c.history_allowed(index)) {
        return "Not a history for this character.\n"; // The original says nothing.
    } else {
        c.set_history(index);
    }
    return {};
}

std::string message(sim::World& world, const Args& args) {
    const auto* rules = world.rules();
    const auto type = args.size() >= 2 ? number(args[1]) : std::nullopt;
    if (!type || !rules || *type < 0 || *type >= static_cast<int>(rules->infobar_types.size())) {
        return "Usage:  infobar_message <type> [string]\n";
    }
    const std::string name = rules->infobar_types[static_cast<std::size_t>(*type)].internal_name;
    // Without a string's number, the type's own line, as the game's messages.
    world.infobar(name, as_int(args, 2, *type));
    return {};
}

} // namespace

std::span<const PlayerCommand> player_commands() { return kCommands; }

std::string run_player_command(sim::World& world, sim::Player& player, const Args& args) {
    if (args.empty()) {
        return {};
    }
    const std::string_view name = args[0];
    if (iequals(name, "infobar_message")) {
        return message(world, args);
    }
    if (iequals(name, "npc_ignore_player")) {
        player.npcs_ignore = !player.npcs_ignore;
        return player.npcs_ignore ? "NPCs will not hear or see the player.\n" : "NPCs will hear and see the player.\n";
    }
    if (iequals(name, "remove_entities_by_class")) {
        if (args.size() < 2) {
            return "Removes all entities of the specified type\n";
        }
        int removed = 0;
        for (const sim::EntityId id : world.find_by_class(args[1])) {
            if (id != player.id() && id != 0 && world.call_input(id, "Kill", "", player.id(), player.id())) {
                ++removed;
            }
        }
        return "Removed " + std::to_string(removed) + " " + args[1] + "'s\n";
    }
    sim::Character* c = player.character();
    if (!c) {
        return {};
    }
    if (iequals(name, "blood") || iequals(name, "faith")) {
        return pool(*c, args);
    }
    if (iequals(name, "vdmg")) {
        return damage(world, player, args);
    }
    if (iequals(name, "vstats")) {
        return stats(*c, args);
    }
    if (iequals(name, "vclan")) {
        return clan(*c, args);
    }
    if (iequals(name, "vgender_int")) {
        return gender(*c, args);
    }
    if (iequals(name, "vhistory")) {
        return history(*c, args);
    }
    return {};
}

bool select_discipline(sim::Character& c, std::string_view which) {
    std::string name;
    int level = 0;
    if (which.starts_with('#')) {
        const auto key = number(which.substr(1));
        if (!key || *key < 1 || *key > static_cast<int>(c.hotkeys.size())) {
            return false;
        }
        const auto& hotkey = c.hotkeys[static_cast<std::size_t>(*key - 1)];
        if (hotkey.type != sim::Character::HotkeyType::Discipline) {
            return false;
        }
        name = hotkey.name;
        level = hotkey.level;
    } else {
        int index = c.discipline_index(which);
        if (index < 0) {
            index = number(which).value_or(-1);
        }
        name = index < 0 ? std::string{} : c.discipline_at(index);
        if (iequals(name, c.selected_discipline)) {
            level = c.selected_level; // The power picked stays.
        }
    }
    if (name.empty() || c.current(name) <= 0) {
        return false;
    }
    c.selected_discipline = name;
    c.selected_level = level;
    return true;
}

} // namespace openbl::game
