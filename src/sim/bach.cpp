#include "openbl/sim/bach.hpp"

#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/damage.hpp"

#include <charconv>
#include <cstdio>
#include <optional>
#include <sstream>
#include <string>

namespace openbl::sim {

bool bach_class(std::string_view classname) {
    return formats::iequals(classname, "npc_VBach");
}

namespace {

// The input's integer (inputdata+8 when its type, +0x18, is 4); none when
// the parameter is not one.
std::optional<int> integer(std::string_view text) {
    int v = 0;
    const char* end = text.data() + text.size();
    const auto [p, ec] = std::from_chars(text.data(), end, v);
    if (ec != std::errc() || text.empty()) {
        return std::nullopt;
    }
    return v;
}

} // namespace

bool BachState::input(std::string_view name, std::string_view parameter) {
    if (formats::iequals(name, "SignalVulnerable")) {
        // InputSigVuln (0x103661d0): he can fight from now on.
        can_fight = true;
        return true;
    }
    if (formats::iequals(name, "GrenadeEnter")) {
        // InputGrenadeEnter (0x10366120): the player's zone. Zone 8 counts
        // only off his perch, zone 10 only on it.
        const std::optional<int> v = integer(parameter);
        if (!v) {
            grenade_zone = 0;
        } else if (*v == 8) {
            grenade_zone = starting_position ? grenade_zone : 8;
        } else if (*v == 10) {
            grenade_zone = starting_position ? 10 : grenade_zone;
        } else {
            grenade_zone = *v;
        }
        return true;
    }
    if (formats::iequals(name, "GrenadeExit")) {
        // InputGrenadeExit (0x10366190): out of the zone he holds.
        if (integer(parameter).value_or(0) == grenade_zone) {
            grenade_zone = 0;
        }
        return true;
    }
    return false;
}

float BachState::take_damage(float points, int bits) {
    if (!can_fight) {
        return -1; // Refused.
    }
    if ((bits & (damage_bits::Bullet | damage_bits::Buckshot)) != 0) {
        if (shield_active) {
            // The blow's float damage zeroed (+0x30, +0x34): a shot does
            // nothing (a shot's damage is the float alone, RangedDamage
            // 0x10268778; a blow's dice would be applied anyway, 0x10330687).
            points = 0;
        } else {
            next_shield = 0;
        }
    } else {
        next_holy_light = 0;
    }
    if (points > 0) {
        hurt = true;
    }
    return points;
}

void BachState::save(formats::KvNode& out) const {
    const auto flag = [&](std::string_view key, bool v) { formats::add_value(out, std::string(key), v ? "1" : "0"); };
    flag("can_fight", can_fight);
    formats::add_number(out, "teleport_state", teleport_state);
    flag("starting_position", starting_position);
    flag("movement_spot", movement_spot);
    flag("can_move", can_move);
    formats::add_number(out, "grenade_zone", grenade_zone);
    formats::add_number(out, "last_grenade", last_grenade);
    flag("shield_active", shield_active);
    formats::add_number(out, "shield_time", shield_time);
    formats::add_number(out, "next_shield", next_shield);
    formats::add_number(out, "next_weapon_switch", next_weapon_switch);
    formats::add_number(out, "next_holy_light", next_holy_light);
    formats::add_number(out, "warning_time", warning_time);
    flag("skip_to_warning", skip_to_warning);
    formats::add_number(out, "skip_time", skip_time);
    flag("was_occluded", was_occluded);
    formats::add_number(out, "occlude_enter", occlude_enter);
    formats::add_number(out, "reused_occlude", reused_occlude);
    char text[120];
    std::snprintf(text, sizeof text, "%.9g %.9g %.9g", last_occlude[0], last_occlude[1], last_occlude[2]);
    formats::add_value(out, "last_occlude", text);
    flag("camper", camper);
    flag("fire_occluded", fire_occluded);
}

void BachState::load(const formats::KvNode& in) {
    const auto flag = [&](std::string_view key, bool fallback) {
        const std::string_view v = formats::value_of(in, key);
        return v.empty() ? fallback : v == "1";
    };
    can_fight = flag("can_fight", can_fight);
    teleport_state = static_cast<int>(formats::number_of(in, "teleport_state", teleport_state));
    starting_position = flag("starting_position", starting_position);
    movement_spot = flag("movement_spot", movement_spot);
    can_move = flag("can_move", can_move);
    grenade_zone = static_cast<int>(formats::number_of(in, "grenade_zone", grenade_zone));
    last_grenade = formats::number_of(in, "last_grenade", last_grenade);
    shield_active = flag("shield_active", shield_active);
    shield_time = formats::number_of(in, "shield_time", shield_time);
    next_shield = formats::number_of(in, "next_shield", next_shield);
    next_weapon_switch = formats::number_of(in, "next_weapon_switch", next_weapon_switch);
    next_holy_light = formats::number_of(in, "next_holy_light", next_holy_light);
    warning_time = formats::number_of(in, "warning_time", warning_time);
    skip_to_warning = flag("skip_to_warning", skip_to_warning);
    skip_time = static_cast<float>(formats::number_of(in, "skip_time", skip_time));
    was_occluded = flag("was_occluded", was_occluded);
    occlude_enter = formats::number_of(in, "occlude_enter", occlude_enter);
    reused_occlude = static_cast<int>(formats::number_of(in, "reused_occlude", reused_occlude));
    std::istringstream v{std::string(formats::value_of(in, "last_occlude"))};
    v >> last_occlude[0] >> last_occlude[1] >> last_occlude[2];
    camper = flag("camper", camper);
    fire_occluded = flag("fire_occluded", fire_occluded);
    rifle_armed = false;
    hurt = false;
}

} // namespace openbl::sim
