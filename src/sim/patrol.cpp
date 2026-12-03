#include "openbl/sim/patrol.hpp"

#include "openbl/formats/keyvalues.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cstdlib>

namespace openbl::sim {
namespace {

// Per path type: whether it starts at the last point, its step, and the
// type the next pass has.
struct TypeRow {
    bool from_last;
    int step;
    int next;
};
constexpr TypeRow kTypes[4] = {{false, 1, 0}, {true, -1, 1}, {false, 1, 3}, {true, -1, 2}};

int start_of(int type, int count) {
    return std::min(count - 1, kTypes[type & 3].from_last ? count - 1 : 0);
}

std::vector<std::string> tokens(std::string_view text) {
    std::vector<std::string> out;
    std::size_t at = 0;
    while (at < text.size()) {
        const std::size_t end = std::min(text.find_first_of(" ,", at), text.size());
        if (end > at) {
            out.emplace_back(text.substr(at, end - at));
        }
        at = end + 1;
    }
    return out;
}

} // namespace

void PatrolPath::begin() {
    index = points.empty() ? -1 : start_of(type, static_cast<int>(points.size()));
}

bool PatrolPath::advance() {
    const int count = static_cast<int>(points.size());
    if (count == 0 || index < 0) {
        return false;
    }
    index += kTypes[type & 3].step;
    if (index >= 0 && index < count) {
        return true;
    }
    if (repeats <= 0) {
        index = -1;
        return false;
    }
    --repeats;
    type = kTypes[type & 3].next;
    index = start_of(type, count);
    return true;
}

PatrolSetup parse_patrol_setup(std::string_view text) {
    PatrolSetup out;
    const auto parts = tokens(text);
    out.repeats = parts.empty() ? 0 : std::atoi(parts[0].c_str());
    if (out.repeats < 0) {
        out.warnings.emplace_back("Could not get repeat type");
        return out;
    }
    out.ok = true;
    const std::string type = parts.size() > 1 ? parts[1] : std::string();
    if (type.size() == 1 && type[0] >= '0' && type[0] <= '3') {
        out.type = type[0] - '0';
    } else {
        out.warnings.emplace_back("Invalid Path Type String");
    }
    std::string_view name = parts.size() > 2 ? std::string_view(parts[2]) : std::string_view();
    for (const std::string_view prefix : {"SCHED_TROIKA_", "SCHED_"}) {
        if (name.size() > prefix.size() && formats::iequals(name.substr(0, prefix.size()), prefix)) {
            name.remove_prefix(prefix.size());
            break;
        }
    }
    if (formats::iequals(name, "FOLLOW_PATROL_PATH")) {
        out.kind = PatrolKind::Run;
    } else if (formats::iequals(name, "FOLLOW_PATROL_PATH_WALK")) {
        out.kind = PatrolKind::Walk;
    } else if (formats::iequals(name, "FOLLOW_PATROL_PATH_HUNT")) {
        out.kind = PatrolKind::Hunt;
    }
    return out;
}

EntityId find_patrol_point(const World& world, std::string_view group) {
    for (std::size_t i = world.entity_count(); i-- > 0;) {
        const Entity* e = world.entity(static_cast<EntityId>(i));
        if (!e || e->removed()) {
            continue;
        }
        const int hint = static_cast<int>(e->number("hinttype", 0.0f));
        if ((hint == 10000 || hint == 800) && e->value("Group") == group) {
            return static_cast<EntityId>(i);
        }
    }
    return kNoEntity;
}

} // namespace openbl::sim
