#include "openbl/sim/interesting_place.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cstdlib>
#include <string>

namespace openbl::sim {
namespace {

formats::Vec3 vec3_of(std::string_view text) {
    formats::Vec3 out{};
    const std::string s(text);
    const char* p = s.c_str();
    for (int k = 0; k < 3; ++k) {
        char* end = nullptr;
        out[static_cast<std::size_t>(k)] = std::strtof(p, &end);
        if (end == p) {
            break;
        }
        p = end;
    }
    return out;
}

} // namespace

std::uint32_t place_groups(std::string_view list) {
    std::uint32_t mask = 0;
    std::size_t at = 0;
    while (at < list.size()) {
        while (at < list.size() && list[at] == ' ') {
            ++at;
        }
        const std::size_t end = std::min(list.find(' ', at), list.size());
        if (end > at) {
            const int n = std::atoi(std::string(list.substr(at, end - at)).c_str());
            if (n >= 1 && n <= 32) {
                mask |= std::uint32_t{1} << (n - 1);
            }
        }
        at = end;
    }
    return mask;
}

InterestingPlace::InterestingPlace(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    const int group = static_cast<int>(number("group_id", 1));
    group_ = group >= 1 && group <= 32 ? std::uint32_t{1} << (group - 1) : 1;
    rating_ = std::clamp(static_cast<int>(number("rating", 3)), 0, 5);
    capacity_ = std::max(static_cast<int>(number("max_npcs", 1)), 0);
    enabled_ = number("enabled", 1) != 0;
    match_orientation_ = number("match_orientation", 1) != 0;
    holster_ = number("holster_weapon") != 0;
    min_stay_ = number("min_time");
    max_stay_ = number("max_time");
    mins_ = vec3_of(value("min_bounds"));
    maxs_ = vec3_of(value("max_bounds"));
}

bool InterestingPlace::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                             EntityId caller) {
    if (formats::iequals(name, "Enable") || formats::iequals(name, "Disable")) {
        enabled_ = formats::iequals(name, "Enable");
        world.touch();
        return true;
    }
    return Entity::input(world, name, parameter, activator, caller);
}

bool InterestingPlace::open_to(std::uint32_t groups, const formats::Vec3& from) const {
    // (Hidden or not: 84 places start hidden, Doris's among them, and are
    // gone to all the same once enabled.)
    if (!enabled_ || removed() || static_cast<int>(visitors_.size()) >= capacity_ || (group_ & groups) == 0) {
        return false;
    }
    const formats::Vec3 at = position();
    const float dx = at[0] - from[0], dy = at[1] - from[1], dz = at[2] - from[2];
    return dx * dx + dy * dy + dz * dz <= 1e8f;
}

std::optional<formats::Vec3> InterestingPlace::reserve(EntityId npc, float u, float v) {
    if (!enabled_ || static_cast<int>(visitors_.size()) >= capacity_) {
        return std::nullopt;
    }
    // Between the bounds' edges less the body's: for the usual 32-unit
    // square, within a unit of the middle.
    constexpr float kBody = 17.0f;
    const formats::Vec3 at = position();
    const float lo_x = mins_[0] + kBody, hi_x = maxs_[0] - kBody, lo_y = mins_[1] + kBody, hi_y = maxs_[1] - kBody;
    visitors_.push_back(npc);
    return formats::Vec3{at[0] + lo_x + (hi_x - lo_x) * u, at[1] + lo_y + (hi_y - lo_y) * v, at[2]};
}

void InterestingPlace::arrive(World& world, EntityId npc) {
    if (!arrived(npc)) {
        arrived_.push_back(npc);
        fire_output(world, "OnNPCArrived", npc);
    }
}

void InterestingPlace::release(World& world, EntityId npc) {
    visitors_.erase(std::remove(visitors_.begin(), visitors_.end(), npc), visitors_.end());
    if (arrived(npc)) {
        arrived_.erase(std::remove(arrived_.begin(), arrived_.end(), npc), arrived_.end());
        fire_output(world, "OnNPCLeft", npc);
    }
}

bool InterestingPlace::arrived(EntityId npc) const {
    return std::find(arrived_.begin(), arrived_.end(), npc) != arrived_.end();
}

void add_place_classes(EntityClasses& classes) {
    classes["intersting_place"] = make<InterestingPlace>();
}

} // namespace openbl::sim
