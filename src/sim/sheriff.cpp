#include "openbl/sim/sheriff.hpp"

#include "openbl/formats/state_tree.hpp"

#include <cstdio>
#include <sstream>
#include <string>

namespace openbl::sim {

bool sheriff_man_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VSheriffMan");
}

bool manbat_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VManBat");
}

namespace {

void flag(formats::KvNode& out, std::string_view key, bool v) {
    formats::add_value(out, std::string(key), v ? "1" : "0");
}

bool flag_of(const formats::KvNode& in, std::string_view key, bool fallback) {
    const std::string_view v = formats::value_of(in, key);
    return v.empty() ? fallback : v == "1";
}

} // namespace

void SheriffState::save(formats::KvNode& out) const {
    flag(out, "attacking", attacking);
    flag(out, "dead", dead);
    flag(out, "relayed", relayed);
    formats::add_number(out, "last_teleport", last_teleport);
    formats::add_number(out, "mark", mark);
    char text[120];
    std::snprintf(text, sizeof text, "%.9g %.9g %.9g", last_place[0], last_place[1], last_place[2]);
    formats::add_value(out, "last_place", text);
}

void SheriffState::load(const formats::KvNode& in) {
    attacking = flag_of(in, "attacking", attacking);
    dead = flag_of(in, "dead", dead);
    relayed = flag_of(in, "relayed", relayed);
    last_teleport = formats::number_of(in, "last_teleport", last_teleport);
    mark = static_cast<float>(formats::number_of(in, "mark", mark));
    if (const std::string_view v = formats::value_of(in, "last_place"); !v.empty()) {
        std::istringstream text{std::string(v)};
        text >> last_place[0] >> last_place[1] >> last_place[2];
    }
}

void ManBatState::save(formats::KvNode& out) const {
    flag(out, "flying", flying);
    formats::add_number(out, "node", node);
    flag(out, "stun", stun);
    formats::add_number(out, "script", script);
    flag(out, "minions_scared", minions_scared);
    formats::add_number(out, "screech_until", screech_until);
    formats::add_number(out, "stunned_until", stunned_until);
}

void ManBatState::load(const formats::KvNode& in) {
    flying = flag_of(in, "flying", flying);
    node = static_cast<int>(formats::number_of(in, "node", node));
    stun = flag_of(in, "stun", stun);
    script = static_cast<int>(formats::number_of(in, "script", script));
    minions_scared = flag_of(in, "minions_scared", minions_scared);
    screech_until = formats::number_of(in, "screech_until", screech_until);
    stunned_until = formats::number_of(in, "stunned_until", stunned_until);
}

} // namespace openbl::sim
