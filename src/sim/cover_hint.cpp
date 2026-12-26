#include "openbl/sim/cover_hint.hpp"

#include "classes.hpp"
#include "openbl/formats/keyvalues.hpp"
#include "openbl/formats/state_tree.hpp"
#include "openbl/sim/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <string>

namespace openbl::sim {

CoverHint::CoverHint(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    const std::string_view cls = classname();
    kind_ = cls == "info_node_cover_corner" ? Kind::Corner
            : cls == "info_node_cover_low"  ? Kind::Low
            : cls == "info_node_kick_over"  ? Kind::KickOver
                                            : Kind::Med;
    // CAI_Hint::Spawn (0x102d0b60): a field left at 0 takes its kind's
    // default; the angle becomes the cosine NPCs test against.
    float range = number("target_angle_range");
    dist_min_ = number("target_dist_min");
    dist_max_ = number("target_dist_max");
    float rating = number("hint_rating");
    if (range == 0.0f) {
        range = kind_ == Kind::Corner ? 17.0f : 60.0f;
    }
    if (dist_min_ == 0.0f) {
        dist_min_ = 256.0f;
    }
    if (dist_max_ == 0.0f) {
        dist_max_ = 3.4028235e38f; // FLT_MAX
    }
    if (rating == 0.0f) {
        rating = 3.0f;
    }
    const float half = kind_ == Kind::Corner ? range + 43.0f : range * 0.5f;
    facing_dot_ = std::cos(half * 0.017453292f);
    rating_ = std::clamp(static_cast<int>(rating), 0, 6);
    // m_iGroupID: 1 to 32 is one bit; anything else every group.
    const int group = static_cast<int>(number("group_id"));
    group_ = group >= 1 && group <= 32 ? std::uint32_t{1} << (group - 1) : 0xffffffffu;
    disabled_ = number("StartHintDisabled") != 0;
}

void CoverHint::kicked(World& world, EntityId npc) {
    fire_output(world, "OnNPCKicked", npc);
    const std::string_view group = value("Group");
    if (group.empty()) {
        disabled_ = true;
    } else {
        for (EntityId h = 0; h < world.entity_count(); ++h) {
            if (auto* other = dynamic_cast<CoverHint*>(world.entity(h));
                other && formats::iequals(other->value("Group"), group)) {
                other->disabled_ = true;
            }
        }
    }
    world.touch();
}

bool CoverHint::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                      EntityId caller) {
    if (formats::iequals(name, "EnableHint") || formats::iequals(name, "DisableHint")) {
        // (The original's DisableHint hides it too, 0x102d0a20, and a
        // hidden entity hears nothing but ScriptUnhide: there EnableHint
        // never brings back a hint DisableHint took. *OpenBL's:* it does.)
        disabled_ = formats::iequals(name, "DisableHint");
        world.touch();
        return true;
    }
    if (formats::iequals(name, "ScriptHide") || formats::iequals(name, "ScriptUnhide")) {
        // CAI_Hint's ScriptHide and ScriptUnhide (0x102d0860, 0x102d0890):
        // disabled with the one, enabled with the other; the hiding itself
        // is every entity's (Entity::common_input).
        disabled_ = formats::iequals(name, "ScriptHide");
    }
    return Entity::input(world, name, parameter, activator, caller);
}

ShootAtHint::ShootAtHint(EntityId id, formats::BspEntityPairs kv) : Entity(id, std::move(kv)) {
    // CAI_Hint::Spawn's defaults for hint type 10400 (0x102d0ea1).
    float range = number("target_angle_range");
    dist_min_ = number("target_dist_min");
    dist_max_ = number("target_dist_max");
    if (range == 0.0f) {
        range = 10.0f;
    }
    if (dist_min_ == 0.0f) {
        dist_min_ = 64.0f;
    }
    if (dist_max_ == 0.0f) {
        dist_max_ = 3.4028235e38f; // FLT_MAX
    }
    facing_dot_ = std::cos(range * 0.5f * 0.017453292f);
    disabled_ = number("StartHintDisabled") != 0;
}

bool ShootAtHint::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                        EntityId caller) {
    if (formats::iequals(name, "EnableHint") || formats::iequals(name, "DisableHint")) {
        disabled_ = formats::iequals(name, "DisableHint");
        world.touch();
        return true;
    }
    if (formats::iequals(name, "ScriptHide") || formats::iequals(name, "ScriptUnhide")) {
        disabled_ = formats::iequals(name, "ScriptHide"); // As a cover hint's.
    }
    return Entity::input(world, name, parameter, activator, caller);
}

void ShootAtHint::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "disabled", disabled_ ? "1" : "0");
}

void ShootAtHint::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    disabled_ = formats::value_of(in, "disabled") == "1";
}

bool ShootAtHint::open_to(std::string_view npc, const formats::Vec3& enemy, bool current) const {
    if (disabled() || removed()) {
        return false;
    }
    if (const std::string_view only = value("target_name"); !only.empty() && !formats::iequals(only, npc)) {
        return false;
    }
    const formats::Vec3 at = position();
    const float dx = enemy[0] - at[0], dy = enemy[1] - at[1];
    const float d = std::hypot(dx, dy);
    const float slack = current ? 64.0f : 0.0f;
    if (d < dist_min_ - slack || d > dist_max_ + slack) {
        return false;
    }
    // (m_flTargetAngleRangeDot, against the hint's yaw: 0x102963a2.)
    const float yaw = this->yaw() * 0.017453292f;
    return (std::cos(yaw) * dx + std::sin(yaw) * dy) / std::max(d, 1.1920929e-7f) > facing_dot_;
}

void CoverHint::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    formats::add_value(out, "disabled", disabled_ ? "1" : "0");
}

void CoverHint::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    disabled_ = formats::value_of(in, "disabled") == "1";
}

bool Crosswalk::input(World& world, std::string_view name, std::string_view parameter, EntityId activator,
                      EntityId caller) {
    const bool walk = formats::iequals(name, "Walk");
    if (walk || formats::iequals(name, "DontWalk")) {
        // The links' bits are written as each input comes (0x102f97c0), so
        // of two nodes told different things the later telling holds.
        std::uint32_t last = 0;
        for (const EntityId id : world.find_by_class("info_node_crosswalk")) {
            if (const auto* other = dynamic_cast<const Crosswalk*>(world.entity(id))) {
                last = std::max(last, other->told_);
            }
        }
        told_ = last + 1;
        dont_walk_ = !walk;
        world.touch();
        return true;
    }
    return Entity::input(world, name, parameter, activator, caller);
}

void Crosswalk::save_state(formats::KvNode& out) const {
    Entity::save_state(out);
    if (told_ != 0) {
        formats::add_value(out, "told", std::to_string(told_));
        formats::add_value(out, "dont_walk", dont_walk_ ? "1" : "0");
    }
}

void Crosswalk::load_state(World& world, const formats::KvNode& in) {
    Entity::load_state(world, in);
    told_ = static_cast<std::uint32_t>(std::atoi(std::string(formats::value_of(in, "told")).c_str()));
    dont_walk_ = formats::value_of(in, "dont_walk") == "1";
}

const Crosswalk* crosswalk_at(const World& world, const std::vector<EntityId>& nodes, const formats::Vec3& at) {
    for (const EntityId id : nodes) {
        const auto* node = dynamic_cast<const Crosswalk*>(world.entity(id));
        if (!node || node->removed()) {
            continue;
        }
        const formats::Vec3 p = node->position();
        if (std::abs(p[0] - at[0]) <= 1.0f && std::abs(p[1] - at[1]) <= 1.0f && std::abs(p[2] - at[2]) <= 64.0f) {
            return node;
        }
    }
    return nullptr;
}

bool crossing_shut(const Crosswalk& a, const Crosswalk& b) {
    const Crosswalk& last = a.told() >= b.told() ? a : b;
    return last.told() != 0 && last.dont_walk();
}

void add_cover_classes(EntityClasses& classes) {
    classes["info_node_crosswalk"] = make<Crosswalk>();
    classes["info_node_shoot_at"] = make<ShootAtHint>();
    // (An info_node_hint is what its hinttype says; the other types are
    // read from their keys where they are used.)
    classes["info_node_hint"] = [](EntityId id, formats::BspEntityPairs kv) -> std::unique_ptr<Entity> {
        for (const auto& [key, text] : kv) {
            if (formats::iequals(key, "hinttype") && std::atoi(text.c_str()) == 10400) {
                return std::make_unique<ShootAtHint>(id, std::move(kv));
            }
        }
        return std::make_unique<Entity>(id, std::move(kv));
    };
    for (const char* name : {"info_node_cover_med", "info_node_cover_low", "info_node_cover_corner", "info_node_kick_over"}) {
        classes[name] = make<CoverHint>();
    }
}

} // namespace openbl::sim
